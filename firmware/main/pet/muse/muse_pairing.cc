// Muse pairing: public API (muse_pairing.h) over the ported Link setup code.
#include "muse_pairing.h"

#include <esp_log.h>
#include <esp_timer.h>

#include <algorithm>
#include <mutex>

#include "ble_server.h"
#include "muse_control.h"
#include "muse_glue.h"
#include "muse_provision.h"
#include "muse_store.h"

#define TAG "MusePairing"

namespace pet::muse {
namespace {

std::mutex g_ble_mutex;  // StartPairing / StopBle

// "https://api.muse.ai/x" -> "api.muse.ai"
std::string HostOf(const std::string& url) {
    size_t start = url.find("://");
    start = start == std::string::npos ? 0 : start + 3;
    size_t end = url.find_first_of("/:?#", start);
    return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}


// From the setup-done hook (ShutdownBleTask), without g_ble_mutex: StopBle() takes it.
// After a setup, BLE either keeps advertising (KeepBle()) or stops.
void AfterSetupDone() {
    if (KeepBle()) {
        std::lock_guard<std::mutex> g(g_ble_mutex);
        if (!ble_server_is_started()) return;  // muse ble off / Forget got there first
        ble_server_set_keep_after_setup(true);
        ble_server_begin_advertising();
        provision::SetBleUi("advertising");
        ESP_LOGI(TAG, "paired; BLE stays on (muse ble off to stop it)");
    } else {
        StopBle();
    }
}

// Under g_ble_mutex.
bool StartBleLocked() {
    if (ble_server_is_started()) return true;
    std::string token = SdkToken();
    provision::InitPairing(token);
    std::fill(token.begin(), token.end(), '\0');
    provision::SetSetupDoneHook([] { AfterSetupDone(); });
    ble_server_set_keep_after_setup(IsPaired() && KeepBle());
    ble_server_start(provision::BleName(), provision::Callbacks());
    if (!ble_server_is_started()) {
        ESP_LOGE(TAG, "BLE didn't start");
        return false;
    }
    ESP_LOGI(TAG, "BLE started as %s", provision::BleName());
    return true;
}

}  // namespace

void StartPairing() {
    std::lock_guard<std::mutex> g(g_ble_mutex);
    if (IsPaired()) {
        ESP_LOGI(TAG, "already paired with Muse; forget first to pair again");
        return;
    }
    if (!StartBleLocked()) return;
    ble_server_set_keep_after_setup(false);  // unpaired: plain setup advertising
    provision::OpenSetupWindow("pair");
}

void StartKeptBle() {
    if (!IsPaired() || !KeepBle()) return;
    std::lock_guard<std::mutex> g(g_ble_mutex);
    if (!StartBleLocked()) return;
    ble_server_set_keep_after_setup(true);
    ble_server_begin_advertising();
    provision::SetBleUi("advertising");
}

void SetBleAfterPairing(bool on) {
    if (!SetKeepBle(on)) ESP_LOGW(TAG, "BLE setting not saved");
    if (!IsPaired()) return;  // setup advertising is unaffected
    if (on) {
        StartKeptBle();
    } else {
        ble_server_set_keep_after_setup(false);
        StopBle();
    }
}

void StopBle() {
    std::lock_guard<std::mutex> g(g_ble_mutex);
    if (!ble_server_is_started()) return;
    provision::OnBleStopping();
    ble_server_stop_advertising(false);
    if (ble_server_power_off()) {
        ESP_LOGI(TAG, "BLE stopped (NimBLE and controller deinitialized)");
    } else {
        ESP_LOGW(TAG, "BLE didn't stop");
    }
}

bool IsPaired() { return SetupComplete(); }

bool Forget() {
    if (!provision::ResetSetup("forget")) {
        ESP_LOGE(TAG, "Muse pairing not erased");
        return false;
    }
    ChatPairingChanged();  // the chat session drops its VM and stops connecting
    LinkPairingChanged();  // and the Link control session
    StartPairing();
    return true;
}

std::string StatusLine() {
    std::string line = IsPaired() ? "paired" : "not paired";
    std::string node = NodeId();
    line += ", node ";
    line += node.empty() ? std::string(provision::SetupNodeId()) + " (offered)" : node;
    std::string v2 = ApiUrlV2();
    std::string v1 = ApiUrl();
    line += ", api ";
    line += !v2.empty() ? HostOf(v2) : !v1.empty() ? HostOf(v1) : std::string("default");
    if (!v2.empty()) line += " (api_url_v2 set)";
    std::string noise = NoiseHost();
    line += ", noise ";
    line += noise.empty() ? "default" : noise;
    std::string vm = PreferredVmId();
    line += ", vm ";
    line += vm.empty() ? "none" : vm;
    line += AccessToken().empty() ? ", no tokens" : ", tokens stored";
    line += ", ble ";
    line += !ble_server_is_started()       ? "off"
            : ble_server_has_connection()  ? "connected"
            : ble_server_is_advertising()  ? "advertising"
                                           : "on";
    line += ", ";
    line += provision::StageText();
    return line;
}

void SetConfirmPromptCallback(std::function<void(bool show)> cb) { provision::SetPromptCallback(std::move(cb)); }

bool ConfirmPress() {
    // A tap on the prompt began after the prompt showed (it shows only once armed),
    // so now is a time before the press began at the latest.
    return provision::ConfirmPress(esp_timer_get_time());
}

bool ConfirmPress(int64_t pressed_after_us) { return provision::ConfirmPress(pressed_after_us); }

void SetPairedCallback(std::function<void()> cb) { provision::SetPairedCallback(std::move(cb)); }

}  // namespace pet::muse
