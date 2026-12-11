// Developer console over the USB serial port. Lets a host script drive and inspect the pet:
//   snap               -> prints a base64 JPEG screenshot between SNAP-BEGIN/SNAP-END lines
//   expr <name>        -> show an expression for 4 s
//   event <name>       -> inject a sense event (tap, pet, shake, pickup, ...)
//   theme <name>       -> switch theme
//   theme try <code>   -> show a theme code until the next theme change (not saved);
//                         replies THEME ok / THEME error bad-code
//   theme add <code>   -> save a custom theme (up to 8) and wear it: THEME ok <name> |
//                         THEME error bad-code|full|reserved-name
//   theme list         -> THEME item <builtin|custom|sd> <code> per theme, then THEME end
//   theme remove <name> -> THEME removed <name> | THEME error not-found
//   theme code         -> THEME code <code of the theme being worn>
//   screen <name>      -> open a UI screen (eyes, menu, dice, coin, ttt, clock)
//   status             -> print mood/sensor status JSON
//   wifi <ssid> <pass> | wifi "<ssid>" <pass with spaces> -> save a network, reboot
//   muse token <t>     -> store the Muse SDK token (never echoed); muse status / muse forget-token
//   muse pair | muse confirm | muse forget -> Muse BLE pairing: advertise, confirm the prompt
//                         (bench: physical access), erase the Muse credentials
//   muse vms | muse chat | muse say <text> -> the account's VMs (no tokens), the chat
//                         session's state, a typed turn (reply logged with its timing)
//   muse link [ping]   -> the Link control session's state (connected, registered, last
//                         ping, reconnects); ping sends one link.heartbeat (session.ping)
//   muse talk [stop|status] -> a voice turn, as a double tap on the face (stop: end the
//                         note now, or drop the reply); status: state, timings, levels
//   muse voice key <k> | forget-key | name <Voice> | style <text|none> | on | off |
//              split on|off | say <text> | stop | status -> Muse's spoken replies (Gemini
//                         TTS): the API key (stored, never echoed: a fingerprint only), the
//                         voice, a style prefix, speech on/off, the first sentence as its own
//                         request, a test phrase, and its state and last reply's timeline
//                         (no key, no text)
#include "pet_debug.h"

#include <driver/usb_serial_jtag.h>
#include <driver/usb_serial_jtag_vfs.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <mbedtls/base64.h>
#include <ssid_manager.h>
#include <wifi_manager.h>

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <string>

#include "pet_controller.h"
#include "pet_display.h"
#include "wifi_args.h"
#if CONFIG_PET_MUSE
#include <esp_timer.h>

#include <atomic>
#include <vector>

#include "muse/muse_account.h"
#include "muse/muse_control.h"
#include "muse/muse_glue.h"
#include "muse/muse_pairing.h"
#include "muse/muse_store.h"
#include "muse/muse_talk.h"
#include "muse/muse_voice.h"
#endif

#define TAG "PetDebug"

namespace pet {
namespace {

PetDisplay* g_display = nullptr;

void PrintSnapshot() {
    std::string jpeg;
    if (!g_display->SnapshotToJpeg(jpeg, 70)) {
        printf("SNAP-ERROR\n");
        return;
    }
    printf("\nSNAP-BEGIN %u\n", (unsigned)jpeg.size());
    constexpr size_t kChunk = 384;  // multiple of 3 -> chunks concatenate cleanly
    unsigned char out[kChunk / 3 * 4 + 4];
    for (size_t off = 0; off < jpeg.size(); off += kChunk) {
        size_t n = std::min(kChunk, jpeg.size() - off);
        size_t olen = 0;
        mbedtls_base64_encode(out, sizeof(out), &olen,
                              reinterpret_cast<const unsigned char*>(jpeg.data()) + off, n);
        fwrite(out, 1, olen, stdout);
        fputc('\n', stdout);
    }
    printf("SNAP-END\n");
    fflush(stdout);
}

// Lists the 2.4 GHz networks the radio can see. The station consumes scan results itself, so
// it is paused for the scan and restarted afterwards.
void PrintScan() {
    auto& wm = WifiManager::GetInstance();
    bool was_station = wm.IsInitialized() && !wm.IsConfigMode();
    if (was_station) {
        wm.StopStation();
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    wifi_scan_config_t cfg = {};
    cfg.show_hidden = true;
    esp_err_t err = esp_wifi_scan_start(&cfg, true);
    if (err != ESP_OK) {
        printf("SCAN failed: %s\n", esp_err_to_name(err));
    } else {
        uint16_t n = 30;
        static wifi_ap_record_t recs[30];
        esp_wifi_scan_get_ap_records(&n, recs);
        for (uint16_t i = 0; i < n; ++i) {
            printf("SCAN '%s' ch=%d rssi=%d auth=%d\n", reinterpret_cast<const char*>(recs[i].ssid),
                   recs[i].primary, recs[i].rssi, recs[i].authmode);
        }
        printf("SCAN done (%d)\n", n);
    }
    if (was_station) {
        esp_wifi_stop();
        wm.StartStation();
    }
}

#if CONFIG_PET_MUSE
// `muse say`: when it was sent, and the reply so far. The reply callback runs on the
// chat session's task (PSRAM stack): it only prints and appends, never touches flash.
std::atomic<int64_t> g_say_start_us{0};
int64_t g_say_first_text_us = 0;  // session task only
std::string g_say_reply;          // session task only

void OnMuseReply(muse::ReplyEvent ev, const char* text) {
    int64_t start = g_say_start_us.load();
    long long ms = start ? (esp_timer_get_time() - start) / 1000 : -1;
    switch (ev) {
        case muse::ReplyEvent::kSent:
            g_say_reply.clear();
            g_say_first_text_us = 0;
            printf("MUSE say: sent (+%lld ms)\n", ms);
            break;
        case muse::ReplyEvent::kText:
            if (!g_say_first_text_us) {
                g_say_first_text_us = esp_timer_get_time();
                printf("MUSE say: first reply text after %lld ms\n", ms);
            }
            if (text && g_say_reply.size() < 8192) g_say_reply += text;
            break;
        case muse::ReplyEvent::kFinal:
            if (text) g_say_reply = text;
            break;
        case muse::ReplyEvent::kMessageDone:
            g_say_reply += "\n";
            break;
        case muse::ReplyEvent::kDone:
            printf("MUSE say: done in %lld ms; reply:\n%s\n", ms, g_say_reply.c_str());
            g_say_reply.clear();
            g_say_start_us = 0;
            break;
        case muse::ReplyEvent::kError:
            printf("MUSE say: failed after %lld ms: %s\n", ms, text ? text : "?");
            g_say_start_us = 0;
            break;
        default:
            break;
    }
    fflush(stdout);
}

void PrintVms() {
    std::vector<muse::account::VmSummary> vms;
    std::string binding;
    int64_t t0 = esp_timer_get_time();
    int rc = muse::account::ListVms(&vms, &binding);
    long long ms = (esp_timer_get_time() - t0) / 1000;
    if (rc < 0) {
        printf("MUSE vms: failed (%d) after %lld ms\n", rc, ms);
        return;
    }
    printf("MUSE vms: %d in %lld ms (device key: %s)\n", rc, ms, binding.c_str());
    for (const auto& vm : vms) {
        // An id prefix is enough to tell them apart; tokens are never kept here.
        std::string id = vm.id.size() > 12 ? vm.id.substr(0, 12) + "..." : vm.id;
        printf("MUSE vm %-15s \"%s\"%s%s%s%s\n", id.c_str(), vm.name.c_str(), vm.is_default ? " default" : "",
               vm.setup ? " setup" : "", vm.bound ? " bound" : "", vm.target ? " <- chat" : "");
    }
}

void Say(const std::string& text) {
    if (text.empty()) {
        printf("usage: muse say <text>\n");
        return;
    }
    if (!muse::IsPaired()) {
        printf("MUSE say: not paired\n");
        return;
    }
    if (!muse::ChatStarted()) muse::StartChat();
    static bool callback_set = false;
    if (!callback_set) {
        muse::SetReplyCallback(OnMuseReply);
        callback_set = true;
    }
    g_say_start_us = esp_timer_get_time();
    printf("MUSE say: %u bytes, chat %s\n", (unsigned)text.size(), muse::ChatStatusLine().c_str());
    if (!muse::SendText(text)) {
        printf("MUSE say: chat not running\n");
        g_say_start_us = 0;
    }
}

// "muse voice ...": Muse's spoken replies. The key is never printed (a fingerprint only).
void HandleVoice(const std::string& a) {
    namespace voice = muse::voice;
    size_t sp = a.find(' ');
    std::string sub = a.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : a.substr(sp + 1);
    if (sub == "key") {
        bool ok = voice::SetKey(rest);
        printf("MUSE voice key %s (%s)\n", ok ? "stored" : "rejected", voice::KeyFingerprint().c_str());
    } else if (sub == "forget-key") {
        printf("MUSE voice key %s\n", voice::ForgetKey() ? "erased" : "erase failed");
    } else if (sub == "name") {
        bool ok = voice::SetVoiceName(rest);
        printf("MUSE voice name %s: %s\n", ok ? "set" : "rejected (letters and digits, e.g. Kore)",
               voice::GetSettings().voice.c_str());
    } else if (sub == "style") {
        bool ok = voice::SetStyle(rest == "none" ? "" : rest);
        printf("MUSE voice style %s\n", ok ? (rest == "none" || rest.empty() ? "cleared" : "set") : "rejected (too long)");
    } else if (sub == "on" || sub == "off") {
        bool ok = voice::SetEnabled(sub == "on");
        printf("MUSE voice %s%s\n", sub.c_str(), ok ? "" : " (not saved)");
    } else if (sub == "split" && (rest == "on" || rest == "off")) {
        bool ok = voice::SetSplit(rest == "on");
        printf("MUSE voice split %s%s (two requests per reply when on)\n", rest.c_str(), ok ? "" : " (not saved)");
    } else if (sub == "say") {
        // Spoken outside a talk turn: the mouth moves, the face and captions stay as they are.
        voice::SpeakResult r = voice::Speak(rest.data(), rest.size());
        printf("MUSE voice say: %s (%u bytes)\n", voice::SpeakResultName(r), (unsigned)rest.size());
    } else if (sub == "stop") {
        voice::Cancel();
        printf("MUSE voice: stopped\n");
    } else if (sub == "status" || sub.empty()) {
        printf("MUSE voice: %s\n", voice::StatusLine().c_str());
        printf("MUSE voice timing: %s\n", voice::TimingLine().c_str());
        printf("MUSE voice key: %s\n", voice::KeyFingerprint().c_str());
    } else {
        printf("usage: muse voice key <key> | forget-key | name <Voice> | style <text|none> | on | off | "
               "split on|off | say <text> | stop | status\n");
    }
}

// "muse token <t>" | "muse status" | "muse forget-token" | "muse pair" | "muse confirm" |
// "muse forget" | "muse ble on|off" | "muse vms" | "muse chat" | "muse say <text>" | "muse link [ping]" |
// "muse talk [stop|status]" | "muse voice ...".
// No secret is ever printed.
void HandleMuse(const std::string& a) {
    size_t sp = a.find(' ');
    std::string sub = a.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : a.substr(sp + 1);
    if (sub == "token") {
        bool ok = muse::SetSdkToken(rest);
        printf("MUSE token %s (%s)\n", ok ? "ok" : "rejected", muse::Fingerprint(ok ? rest : "").c_str());
    } else if (sub == "forget-token") {
        printf("MUSE token %s\n", muse::ClearSdkToken() ? "cleared" : "clear failed");
    } else if (sub == "status") {
        printf("MUSE token: %s\n", muse::Fingerprint(muse::SdkToken()).c_str());
        printf("MUSE %s\n", muse::StatusLine().c_str());
        printf("MUSE chat: %s\n", muse::ChatStatusLine().c_str());
        printf("MUSE link: %s\n", muse::LinkShortStatus().c_str());
    } else if (sub == "link") {
        if (rest == "ping") {
            printf("MUSE link ping: %s\n", muse::LinkPing() ? "sent" : "no registered session");
        } else {
            // One "MUSE link" line per status line.
            std::string st = muse::LinkStatusLine();
            size_t pos = 0;
            while (pos <= st.size()) {
                size_t nl = st.find('\n', pos);
                if (nl == std::string::npos) nl = st.size();
                printf("MUSE link: %s\n", st.substr(pos, nl - pos).c_str());
                pos = nl + 1;
            }
        }
    } else if (sub == "ble") {
        if (rest == "on" || rest == "off") muse::SetBleAfterPairing(rest == "on");
        printf("MUSE ble after pairing: %s; %s\n", muse::KeepBle() ? "on" : "off", muse::StatusLine().c_str());
    } else if (sub == "pair") {
        muse::StartPairing();
        printf("MUSE %s\n", muse::StatusLine().c_str());
    } else if (sub == "confirm") {
        printf("MUSE confirm %s\n", muse::ConfirmPress() ? "ok" : "nothing to confirm");
    } else if (sub == "forget") {
        muse::Forget();
        printf("MUSE %s\n", muse::StatusLine().c_str());
    } else if (sub == "vms") {
        PrintVms();
    } else if (sub == "chat") {
        printf("MUSE chat: %s\n", muse::ChatStatusLine().c_str());
    } else if (sub == "say") {
        Say(rest);
    } else if (sub == "talk") {
        auto& pet = PetController::GetInstance();
        if (rest.empty()) {
            // On the pet task, as the gesture: the face and the bubble follow the turn.
            using TalkStart = PetController::TalkStart;
            pet.RequestTalk(true);
            TalkStart r = TalkStart::Pending;
            for (int i = 0; i < 50 && (r = pet.TalkStartOutcome()) == TalkStart::Pending; ++i) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            printf("MUSE talk: %s\n", r == TalkStart::Started        ? "started"
                                     : r == TalkStart::Busy         ? "busy (a turn is running)"
                                     : r == TalkStart::NotConnected ? "chat not ready (no Wi-Fi or not connected)"
                                     : r == TalkStart::NoMemory     ? "can't start (no memory for the talk task)"
                                     : r == TalkStart::NotPaired    ? "not paired"
                                                                    : "requested (no answer yet)");
        } else if (rest == "stop") {
            bool busy = muse::talk::Busy();
            if (busy) pet.RequestTalk(false);
            printf("MUSE talk: %s\n", busy ? "stop requested" : "no turn to stop");
        } else {
            printf("MUSE talk: %s\n", muse::talk::StatusLine().c_str());
            printf("MUSE voice: %s\n", muse::voice::StatusLine().c_str());
        }
    } else if (sub == "voice") {
        HandleVoice(rest);
    } else {
        printf("usage: muse token <mgst_...> | muse status | muse forget-token | muse pair | muse confirm | "
               "muse forget | muse ble on|off | muse vms | muse chat | muse say <text> | muse link [ping] | "
               "muse talk [stop|status] | muse voice ...\n");
    }
}
#endif

void HandleTheme(const std::string& a) {
    auto& pc = PetController::GetInstance();
    auto rest = [&](size_t n) { return a.substr(std::min(n, a.size())); };
    if (a.rfind("try ", 0) == 0) {
        printf(pc.PreviewThemeCode(rest(4)) ? "THEME ok\n" : "THEME error bad-code\n");
    } else if (a.rfind("add ", 0) == 0) {
        std::string name;
        switch (pc.AddCustomTheme(rest(4), &name)) {
            case PetController::ThemeAddResult::Ok: printf("THEME ok %s\n", name.c_str()); break;
            case PetController::ThemeAddResult::BadCode: printf("THEME error bad-code\n"); break;
            case PetController::ThemeAddResult::Full: printf("THEME error full\n"); break;
            case PetController::ThemeAddResult::ReservedName: printf("THEME error reserved-name\n"); break;
        }
    } else if (a == "list") {
        for (const auto& [kind, code] : pc.ThemeCodes()) printf("THEME item %s %s\n", kind.c_str(), code.c_str());
        printf("THEME end\n");
    } else if (a.rfind("remove ", 0) == 0) {
        std::string name = rest(7);
        if (pc.RemoveCustomTheme(name)) printf("THEME removed %s\n", name.c_str());
        else printf("THEME error not-found\n");
    } else if (a == "code") {
        printf("THEME code %s\n", pc.WornThemeCode().c_str());
    } else {
        pc.SetThemeByName(a, true);
    }
}

void Handle(char* line) {
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = '\0';
    std::string a = arg ? arg : "";
    auto& pc = PetController::GetInstance();
    if (strcmp(line, "snap") == 0) {
        PrintSnapshot();
    } else if (strcmp(line, "expr") == 0) {
        pc.DebugExpression(a);
    } else if (strcmp(line, "event") == 0) {
        pc.DebugEvent(a);
    } else if (strcmp(line, "theme") == 0) {
        HandleTheme(a);
    } else if (strcmp(line, "screen") == 0) {
        pc.DebugScreen(a);
    } else if (strcmp(line, "imu") == 0) {
        pc.DebugImu();
    } else if (strcmp(line, "status") == 0) {
        printf("STATUS %s\n", pc.StatusJson().c_str());
    } else if (strcmp(line, "mem") == 0) {
        auto stat = [](const char* name, uint32_t caps) {
            printf("MEM %-8s total=%7u free=%7u min_free=%7u largest=%7u\n", name,
                   (unsigned)heap_caps_get_total_size(caps), (unsigned)heap_caps_get_free_size(caps),
                   (unsigned)heap_caps_get_minimum_free_size(caps),
                   (unsigned)heap_caps_get_largest_free_block(caps));
        };
        stat("internal", MALLOC_CAP_INTERNAL);
        stat("psram", MALLOC_CAP_SPIRAM);
        stat("dma", MALLOC_CAP_DMA);
        printf("MEM stack    console min_free=%u\n", (unsigned)uxTaskGetStackHighWaterMark(nullptr));
        uint64_t total = 0, free_bytes = 0;
        if (pc.SdUsage(total, free_bytes)) {
            printf("MEM sdcard   total=%llu MB free=%llu MB used=%llu MB\n", total >> 20, free_bytes >> 20,
                   (total - free_bytes) >> 20);
        } else {
            printf("MEM sdcard   not mounted\n");
        }
    } else if (strcmp(line, "clock") == 0) {
        pc.DebugClock(a);
    } else if (strcmp(line, "alarm") == 0) {
        int h = 0, m = 0;
        if (a == "off") {
            auto st = pc.settings();
            pc.SetAlarm(false, st.alarm_hour, st.alarm_minute);
            pc.StopAlarm();
        } else if (sscanf(a.c_str(), "%d:%d", &h, &m) == 2) {
            pc.SetAlarm(true, h, m);
        }
        auto st = pc.settings();
        printf("ALARM %s %02d:%02d\n", st.alarm_on ? "on" : "off", st.alarm_hour, st.alarm_minute);
    } else if (strcmp(line, "scan") == 0) {
        PrintScan();
    } else if (strcmp(line, "wifi") == 0) {
        // "wifi <ssid> <password>" (the password is the last word, so SSIDs may contain spaces)
        // or "wifi \"<ssid>\" <password>" (the password is the rest of the line: spaces allowed,
        // empty for an open network). Saved to NVS like the setup portal does; the board
        // reboots and joins it.
        std::string ssid, pass;
        if (!ParseWifiArgs(a, &ssid, &pass)) {
            printf("usage: wifi <ssid> <password> | wifi \"<ssid>\" <password with spaces>\n");
        } else {
            SsidManager::GetInstance().AddSsid(ssid, pass);
            printf("WIFI saved '%s', rebooting\n", ssid.c_str());
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
        }
#if CONFIG_PET_MUSE
    } else if (strcmp(line, "muse") == 0) {
        HandleMuse(a);
#endif
    } else if (line[0]) {
        printf("unknown command: %s\n", line);
    }
    fflush(stdout);
}

void ConsoleTask(void*) {
    char line[256];
    size_t len = 0;
    while (true) {
        int c = fgetc(stdin);
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (c == '\r') continue;
        if (c == '\n') {
            line[len] = '\0';
            Handle(line);
            len = 0;
        } else if (len + 1 < sizeof(line)) {
            line[len++] = static_cast<char>(c);
        }
    }
}

}  // namespace

void StartDebugConsole(PetDisplay* display) {
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    g_display = display;
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "USB serial driver install failed; debug console disabled");
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    xTaskCreate(ConsoleTask, "pet_debug", 6144, nullptr, 2, nullptr);
    ESP_LOGI(TAG, "Debug console ready (snap/expr/event/theme/screen/status)");
#else
    (void)display;
#endif
}

}  // namespace pet
