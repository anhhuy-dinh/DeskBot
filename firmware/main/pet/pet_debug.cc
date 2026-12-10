// Developer console over the USB serial port. Lets a host script drive and inspect the pet:
//   snap               -> prints a base64 JPEG screenshot between SNAP-BEGIN/SNAP-END lines
//   expr <name>        -> show an expression for 4 s
//   event <name>       -> inject a sense event (tap, pet, shake, pickup, ...)
//   theme <name>       -> switch theme
//   screen <name>      -> open a UI screen (eyes, menu, dice, coin, ttt, clock)
//   status             -> print mood/sensor status JSON
//   muse token <t>     -> store the Muse SDK token (never echoed); muse status / muse forget-token
//   muse pair | muse confirm | muse forget -> Muse BLE pairing: advertise, confirm the prompt
//                         (bench: physical access), erase the Muse credentials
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
#include <string>

#include "pet_controller.h"
#include "pet_display.h"
#if CONFIG_PET_MUSE
#include "muse/muse_pairing.h"
#include "muse/muse_store.h"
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
// "muse token <t>" | "muse status" | "muse forget-token" | "muse pair" | "muse confirm" |
// "muse forget". No secret is ever printed.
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
    } else if (sub == "pair") {
        muse::StartPairing();
        printf("MUSE %s\n", muse::StatusLine().c_str());
    } else if (sub == "confirm") {
        printf("MUSE confirm %s\n", muse::ConfirmPress() ? "ok" : "nothing to confirm");
    } else if (sub == "forget") {
        muse::Forget();
        printf("MUSE %s\n", muse::StatusLine().c_str());
    } else {
        printf("usage: muse token <mgst_...> | muse status | muse forget-token | muse pair | muse confirm | "
               "muse forget\n");
    }
}
#endif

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
        pc.SetThemeByName(a, true);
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
        // "wifi <ssid> <password>": the password is the last word, so SSIDs may contain spaces.
        // Saved to NVS like the setup portal does; the board reboots and joins it.
        size_t sp = a.rfind(' ');
        std::string ssid = sp == std::string::npos ? a : a.substr(0, sp);
        std::string pass = sp == std::string::npos ? "" : a.substr(sp + 1);
        if (ssid.empty() || ssid.size() > 32 || pass.size() > 64) {
            printf("usage: wifi <ssid> <password>\n");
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
