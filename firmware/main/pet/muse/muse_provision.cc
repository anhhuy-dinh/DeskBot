/*
 * Portions Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * Modified for DeskBot: esp32/main/app.c and identity.c setup flow ported to C++ onto muse_store (NVS "muse") and xiaozhi Wi-Fi; Wi-Fi Link build path only.
 */
// Muse Link setup, the application side (see muse_provision.h). Ported from the Muse
// gadget SDK's esp32/main/app.c and identity.c (Apache-2.0, components/MUSE_NOTICE.md)
// for its Wi-Fi Link build on this board (CONFIG_MUSE_ENABLED: Wi-Fi "required", one
// press within PAIRING_CONFIRM_WINDOW_MS, pair then leave BLE). The statuses, their
// order and their reasons are the reference's; storage is muse_store (NVS "muse"),
// Wi-Fi is xiaozhi's (muse_setup_wifi). Secrets are never logged.
#include "muse_provision.h"

#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" {
#include "cJSON.h"
#include "link_pairing.h"
}
#include "muse_control.h"
#include "muse_glue.h"
#include "muse_setup_wifi.h"
#include "muse_store.h"
#include "ssid_manager.h"
#include "wifi_manager.h"

#define TAG "MuseSetup"

namespace pet::muse::provision {
namespace {

constexpr int kWifiConnectTimeoutMs = 60000;  // app.c WIFI_CONNECT_TIMEOUT_MS
constexpr int kMaxScanResults = 25;           // app.c MAX_SCAN_RESULTS
constexpr uint32_t kConfirmWindowMs = 60 * 1000;          // PAIRING_CONFIRM_WINDOW_MS
// PAIRING_CONFIRMED_IDLE_TIMEOUT_MS is 120 s; 10 min leaves time to type a Wi-Fi
// password in the app (link_pairing.c's deadlines match).
constexpr uint32_t kConfirmedIdleTimeoutMs = 600 * 1000;
constexpr uint32_t kTaskStack = 4096;

// ---- Identity (identity.c) ----------------------------------------------------------
// The device advertises as "MuseGadget-XXXXXX" and offers node id "gadget-xxxxxx",
// XXXXXX the last 3 Wi-Fi STA MAC octets.
char g_setup_node_id[32];
char g_ble_name[32];
char g_mac[18];
char g_device_id[48];
// Borrowed by link_pairing for as long as BLE runs (InitPairing only before start).
char g_sdk_token[160];

void IdentityInit() {
    static bool done = false;
    if (done) return;
    uint8_t mac[6] = {0};
    esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) ESP_LOGW(TAG, "STA MAC unavailable (%s); using zeros", esp_err_to_name(err));
    snprintf(g_setup_node_id, sizeof(g_setup_node_id), "gadget-%02x%02x%02x", mac[3], mac[4], mac[5]);
    snprintf(g_ble_name, sizeof(g_ble_name), "MuseGadget-%02X%02X%02X", mac[3], mac[4], mac[5]);
    snprintf(g_mac, sizeof(g_mac), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5]);
    snprintf(g_device_id, sizeof(g_device_id), "hatch-link:%s", g_mac);
    ESP_LOGI(TAG, "node_id=%s ble_name=%s", g_setup_node_id, g_ble_name);
    done = true;
}

// ---- State ---------------------------------------------------------------------------

SemaphoreHandle_t g_operation_gate = nullptr;     // one setup operation at a time
SemaphoreHandle_t g_setup_window_lock = nullptr;  // prompt / stage / timers

std::atomic<const char*> g_setup_stage{"idle"};
std::mutex g_ui_mutex;
char g_ui_status[48] = "boot";
char g_ui_ble[40] = "idle";

uint32_t g_confirm_generation = 0;
uint32_t g_confirm_session_generation = 0;
enum class ConfirmTo { kNone, kPress, kIdle };
esp_timer_handle_t g_confirm_timer = nullptr;
ConfirmTo g_confirm_to = ConfirmTo::kNone;  // under the setup window lock
uint32_t g_confirm_to_generation = 0;

constexpr unsigned kScanRefreshRunning = 1u << 0;
constexpr unsigned kScanRefreshReplyPending = 1u << 1;
std::atomic<unsigned> g_scan_refresh_flags{0};

std::recursive_mutex g_cb_mutex;
std::function<void(bool)> g_prompt_cb;
bool g_prompt_reported = false;
std::function<void()> g_paired_cb;
std::function<void()> g_done_hook;

void EnsureInit() {
    if (!g_operation_gate) {
        g_operation_gate = xSemaphoreCreateBinary();
        if (g_operation_gate) xSemaphoreGive(g_operation_gate);
    }
    if (!g_setup_window_lock) g_setup_window_lock = xSemaphoreCreateMutex();
    IdentityInit();
}

void UiSetStatus(const char* s) {
    std::lock_guard<std::mutex> g(g_ui_mutex);
    snprintf(g_ui_status, sizeof(g_ui_status), "%s", s);
}

void UiSetBle(const char* s) {
    std::lock_guard<std::mutex> g(g_ui_mutex);
    snprintf(g_ui_ble, sizeof(g_ui_ble), "%s", s);
}

void SetupStageSet(const char* stage) {
    const char* before = g_setup_stage.load();
    if (strcmp(before, stage) != 0) ESP_LOGI(TAG, "setup stage: %s -> %s", before, stage);
    g_setup_stage.store(stage);
}

// The confirm prompt is up while the stage is "confirm" (app.c prompt_shown()). The UI
// hears each change once, in order, outside the setup window lock.
void SyncPrompt() {
    std::lock_guard<std::recursive_mutex> g(g_cb_mutex);
    bool shown = strcmp(g_setup_stage.load(), "confirm") == 0;
    if (shown == g_prompt_reported) return;
    g_prompt_reported = shown;
    if (g_prompt_cb) g_prompt_cb(shown);
}

void SetupWindowLockTake() {
    if (g_setup_window_lock) xSemaphoreTake(g_setup_window_lock, portMAX_DELAY);
}

void SetupWindowLockGive() {
    if (g_setup_window_lock) xSemaphoreGive(g_setup_window_lock);
    SyncPrompt();
}

bool OperationGateTake(TickType_t wait_ticks, const char* operation) {
    if (g_operation_gate && xSemaphoreTake(g_operation_gate, wait_ticks) == pdTRUE) return true;
    ESP_LOGW(TAG, "%s blocked; another setup operation is active", operation);
    return false;
}

void OperationGateGive() {
    if (g_operation_gate) xSemaphoreGive(g_operation_gate);
}

uint32_t AdvanceConfirmGenerationLocked() {
    if (g_confirm_to != ConfirmTo::kNone) {
        esp_timer_stop(g_confirm_timer);  // the generation check guards a callback already running
        g_confirm_to = ConfirmTo::kNone;
    }
    return ++g_confirm_generation;
}

// ---- Confirm timeouts (app.c) -------------------------------------------------------

void ConfirmTimerFire(void* arg);

BaseType_t StartConfirmTimeout(ConfirmTo kind, uint32_t generation, uint32_t session_generation) {
    SetupWindowLockTake();
    BaseType_t rc = pdPASS;
    if (g_confirm_generation == generation && link_pairing_session_is_current(session_generation)) {
        g_confirm_session_generation = session_generation;
        if (!g_confirm_timer) {
            esp_timer_create_args_t t = {};
            t.callback = ConfirmTimerFire;
            t.name = "pair_to";
            if (esp_timer_create(&t, &g_confirm_timer) != ESP_OK) rc = pdFAIL;
        }
        if (rc == pdPASS) {
            uint32_t ms = kind == ConfirmTo::kPress ? kConfirmWindowMs : kConfirmedIdleTimeoutMs;
            esp_timer_stop(g_confirm_timer);
            g_confirm_to = kind;
            g_confirm_to_generation = generation;
            if (esp_timer_start_once(g_confirm_timer, static_cast<uint64_t>(ms) * 1000) != ESP_OK) {
                g_confirm_to = ConfirmTo::kNone;
                rc = pdFAIL;
            }
        }
    }
    SetupWindowLockGive();
    return rc;
}

// The press window ran out.
void ConfirmTimeoutTask(void* arg) {
    uint32_t generation = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    SetupWindowLockTake();
    bool current = g_confirm_generation == generation;
    uint32_t session_generation = current ? g_confirm_session_generation : 0;
    current = current && link_pairing_session_is_current(session_generation);
    if (current) UiSetStatus("pairing_confirm_timeout");
    SetupWindowLockGive();

    if (current) {
        ESP_LOGW(TAG, "pairing confirmation timed out");
        ble_server_send_pairing_status("pairing_confirm_timeout", session_generation);
        vTaskDelay(pdMS_TO_TICKS(100));
        ble_server_disconnect_pairing_session(session_generation);
    }
    vTaskDelete(nullptr);
}

// The confirmed session's idle limit: no provisioning in time.
void ConfirmedIdleTimeoutTask(void* arg) {
    uint32_t generation = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    SetupWindowLockTake();
    bool current = g_confirm_generation == generation;
    uint32_t session_generation = current ? g_confirm_session_generation : 0;
    current = current && link_pairing_session_is_current(session_generation) &&
              !link_pairing_provisioning_session_valid(0);
    if (current) UiSetStatus("pairing_confirm_timeout");
    SetupWindowLockGive();

    if (current) {
        ESP_LOGW(TAG, "confirmed pairing session timed out before provisioning");
        ble_server_send_pairing_status("pairing_confirm_timeout", session_generation);
        vTaskDelay(pdMS_TO_TICKS(100));
        ble_server_disconnect_pairing_session(session_generation);
    }
    vTaskDelete(nullptr);
}

// On the esp_timer task, which mustn't be held up: the timeout's status send runs on
// a short-lived task.
void ConfirmTimerFire(void*) {
    SetupWindowLockTake();
    // A one-shot isn't active in its own callback unless it was re-armed while this
    // one waited for the lock: that timeout isn't due yet.
    ConfirmTo kind = esp_timer_is_active(g_confirm_timer) ? ConfirmTo::kNone : g_confirm_to;
    uint32_t generation = g_confirm_to_generation;
    if (kind != ConfirmTo::kNone) g_confirm_to = ConfirmTo::kNone;
    SetupWindowLockGive();
    void* g = reinterpret_cast<void*>(static_cast<uintptr_t>(generation));
    BaseType_t rc = pdPASS;
    if (kind == ConfirmTo::kPress) {
        rc = xTaskCreate(ConfirmTimeoutTask, "pair_confirm_to", kTaskStack, g, 4, nullptr);
    } else if (kind == ConfirmTo::kIdle) {
        rc = xTaskCreate(ConfirmedIdleTimeoutTask, "pair_idle_to", kTaskStack, g, 4, nullptr);
    }
    if (rc != pdPASS) {
        // No memory for the task: still end the session, without its status.
        SetupWindowLockTake();
        bool current = g_confirm_generation == generation;
        uint32_t session_generation = current ? g_confirm_session_generation : 0;
        current = current && link_pairing_session_is_current(session_generation) &&
                  (kind == ConfirmTo::kPress || !link_pairing_provisioning_session_valid(0));
        if (current) UiSetStatus("pairing_confirm_timeout");
        SetupWindowLockGive();
        ESP_LOGE(TAG, "no memory for the pairing timeout's task");
        if (current) ble_server_disconnect_pairing_session(session_generation);
    }
}

// ---- Confirmation (app.c) -----------------------------------------------------------

void NotifyPairingConfirmed(uint32_t session_generation) {
    // Serialize the short UI update with disconnect cleanup, but release this lock
    // before notifications: sending their BLE chunks can take seconds.
    SetupWindowLockTake();
    if (!link_pairing_session_is_current(session_generation) || !ble_server_has_connection() ||
        !link_pairing_session_confirmed() || link_pairing_provisioning_session_valid(0)) {
        SetupWindowLockGive();
        return;
    }
    uint32_t generation = AdvanceConfirmGenerationLocked();
    SetupStageSet("confirmed");
    UiSetStatus("pairing_confirmed");
    SetupWindowLockGive();
    if (!g_sdk_token[0]) {
        // pairing_confirmed goes without sdk_token: the app shows its "SDK token
        // missing" error and can't mint the device token pair.
        ESP_LOGW(TAG, "no SDK token: the Muse app can't finish setup (muse token mgst_... on the console)");
    }
    if (StartConfirmTimeout(ConfirmTo::kIdle, generation, session_generation) != pdPASS) {
        ESP_LOGE(TAG, "failed to start confirmed-session idle timer");
        ble_server_send_pairing_status("error_pairing_unavailable", session_generation);
        ble_server_disconnect_pairing_session(session_generation);
        return;
    }
    if (!ble_server_send_pairing_status("pairing_confirmed", session_generation)) {
        ble_server_disconnect_pairing_session(session_generation);
    }
}

void NotifyPairingConfirmedTask(void* arg) {
    NotifyPairingConfirmed(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg)));
    vTaskDelete(nullptr);
}

bool PromptShown() {
    SetupWindowLockTake();
    bool shown = strcmp(g_setup_stage.load(), "confirm") == 0;
    SetupWindowLockGive();
    return shown;
}

void OnPairingClientFinished(uint32_t session_generation) {
    if (!link_pairing_session_is_current(session_generation)) return;
    if (!ble_server_has_connection() || !link_pairing_confirmation_required()) return;

    // Emit the required prompt before arming the press. An early press must not make
    // pairing_confirmed overtake the record mobile expects first.
    if (!ble_server_send_pairing_status("confirm_required", session_generation)) {
        ble_server_disconnect_pairing_session(session_generation);
        return;
    }
    SetupWindowLockTake();
    if (!link_pairing_arm_confirmation(session_generation)) {
        SetupWindowLockGive();
        return;
    }
    uint32_t generation = AdvanceConfirmGenerationLocked();
    SetupStageSet("confirm");
    UiSetStatus("confirm_required");
    SetupWindowLockGive();  // the UI shows the prompt (SyncPrompt)

    if (StartConfirmTimeout(ConfirmTo::kPress, generation, session_generation) != pdPASS) {
        ESP_LOGE(TAG, "failed to start pairing confirmation timer");
        ble_server_send_pairing_status("error_pairing_unavailable", session_generation);
        ble_server_disconnect_pairing_session(session_generation);
    }
}

void EnterAdvertisingState(const char* reason) {
    if (SetupComplete()) return;
    ESP_LOGI(TAG, "%s - advertising (always on while unpaired)", reason);
    SetupWindowLockTake();
    SetupStageSet("advertising");
    SetupWindowLockGive();
    UiSetBle("advertising");
    UiSetStatus("pairing_advertising");
    ble_server_begin_advertising();
}

void OnClientConnected() { UiSetBle("connected"); }

// On the NimBLE host task (GAP disconnect or host reset).
void OnClientDisconnected() {
    g_scan_refresh_flags.fetch_and(~kScanRefreshReplyPending);
    if (SetupComplete()) return;

    SetupWindowLockTake();
    AdvanceConfirmGenerationLocked();
    // Always fall back to advertising while unpaired.
    SetupStageSet("advertising");
    SetupWindowLockGive();
    UiSetBle("advertising");
    UiSetStatus("pairing_advertising");
    ble_server_begin_advertising();
}

// ---- Provisioning (app.c on_provision, Wi-Fi required, PAIR_THEN_RESTART) -----------

void SetupFailForSession(const char* stage, const char* status, const char* reason, uint32_t session_generation) {
    bool wifi_only = strcmp(stage, "wifi") == 0;
    ESP_LOGW(TAG, "pairing failed at stage '%s' (%s); wiping partial state for clean re-pair", stage, status);
    // setup_wipe_to_clean(SETUP_RESET_KEEP_WIFI): the pairing goes, Wi-Fi and the SDK
    // token stay.
    bool cleared = ClearPairing();
    const char* reported_status = cleared ? status : "error_storage";
    SetupWindowLockTake();
    if (session_generation != 0 && !link_pairing_session_is_current(session_generation)) {
        SetupWindowLockGive();
        return;
    }
    SetupStageSet("failed");
    UiSetStatus(reported_status);
    SetupWindowLockGive();
    if (session_generation != 0) {
        ble_server_send_pairing_status_reason(reported_status, cleared ? reason : "", session_generation);
    } else {
        ble_server_send_status(reported_status);
    }
    if (wifi_only) {
        // The session stays: the phone may send another network.
        SetupWindowLockTake();
        if (!link_pairing_extend_provisioning_deadline(session_generation)) {
            SetupWindowLockGive();
            return;
        }
        uint32_t generation = AdvanceConfirmGenerationLocked();
        SetupWindowLockGive();
        StartConfirmTimeout(ConfirmTo::kIdle, generation,
                            session_generation != 0 ? session_generation : link_pairing_session_generation());
    } else if (session_generation != 0) {
        ble_server_disconnect_pairing_session(session_generation);
    } else {
        link_pairing_reset();
        ble_server_delayed_disconnect(500);
    }
}

bool RequireProvisioningPairingSession(uint32_t session_generation) {
    if (link_pairing_provisioning_session_valid(session_generation)) return true;
    SetupFailForSession("pairing", "auth_failed", "", session_generation);
    return false;
}

// The node id device_info offered goes with the tokens, stored first.
bool AcceptPairingCredentials(const char* access_token, const char* refresh_token, const char* username) {
    if (!access_token || !*access_token) return false;
    bool ok = false;
    if (!SetNodeId(g_setup_node_id)) {
        ESP_LOGW(TAG, "could not store the node id");
    } else if (refresh_token && *refresh_token) {
        ok = StoreTokenPair(access_token, refresh_token);
        if (ok) SetUsername(username ? username : "");
    } else {
        // The reference mints a device token pair over Wi-Fi here; provision_v2 always
        // carries a refresh token (ble_server.c requires it), so this port doesn't.
        ESP_LOGW(TAG, "no refresh_token supplied; minting is not supported");
    }
    return ok;
}

// Only with this setup's stored credentials.
bool SaveSetupEndpoints(const char* api_url, const char* api_url_v2, const char* noise_host) {
    bool api_saved = SetApiUrl(api_url ? api_url : "");
    bool api_v2_saved = SetApiUrlV2(api_url_v2 ? api_url_v2 : "");
    bool noise_saved = SetNoiseHost(noise_host ? noise_host : "");
    return api_saved && api_v2_saved && noise_saved;
}

bool SaveSetupVm(const char* preferred_vm_id) { return SetPreferredVmId(preferred_vm_id ? preferred_vm_id : ""); }

// Runs under the pairing lock (link_pairing_commit_provisioning): the setup marker.
bool CommitSetup(void) { return MarkSetupComplete(); }

void ShutdownBleTask(void*) {
    // Let auth_ok reach the phone first (the reference restarts 2 s after it).
    vTaskDelay(pdMS_TO_TICKS(2000));
    UiSetBle("off");
    std::function<void()> hook;
    {
        std::lock_guard<std::recursive_mutex> g(g_cb_mutex);
        hook = g_done_hook;
    }
    if (hook) hook();
    vTaskDelete(nullptr);
}

void StopSetupBle(const char* reason) {
    SetupWindowLockTake();
    AdvanceConfirmGenerationLocked();
    SetupWindowLockGive();
    ESP_LOGI(TAG, "setup complete via %s; BLE stops unless kept on", reason);
    if (xTaskCreate(ShutdownBleTask, "ble_stop", kTaskStack, nullptr, 4, nullptr) != pdPASS) {
        ESP_LOGW(TAG, "failed to start BLE stop task");
        ble_server_stop_advertising(false);
    }
}

// Commits the setup; auth_ok goes out once that holds, before BLE stops.
bool CompleteSetupAndStopBle(const char* reason, uint32_t session_generation) {
    if (session_generation != 0) {
        if (!link_pairing_commit_provisioning(session_generation, CommitSetup)) return false;
        ble_server_send_pairing_status("auth_ok", session_generation);
    } else if (!MarkSetupComplete()) {
        ESP_LOGW(TAG, "failed to mark setup complete");
    }
    StopSetupBle(reason);
    return true;
}

struct ProvisionState {
    std::vector<SsidItem> wifi_before;  // the saved networks before this setup's own
    std::string saved_ssid;
    bool wifi_saved = false;
    bool committed = false;
};

void ProvisionWithGateHeld(ProvisionState& st, const char* ssid, const char* password, wifi_known_auth_t auth,
                           const char* access_token, const char* refresh_token, const char* username,
                           const char* ota_url, const char* api_url, const char* api_url_v2,
                           const char* noise_host, const network_proxy_config_t* proxy,
                           const device_key_binding_t* device_key, const char* preferred_vm_id,
                           uint32_t session_generation) {
    // A queued callback may be stale before it ever owned the operation gate.
    if (!link_pairing_provisioning_session_valid(session_generation)) return;

    // Token-only setup (Wi-Fi optional, no ssid): DeskBot keeps its own Wi-Fi.
    const bool token_only = !ssid || !*ssid;
    // Already online on the network the app names: keep the connection, no rejoin.
    wifi_ap_record_t ap = {};
    const bool already_on = !token_only && WifiManager::GetInstance().IsConnected() &&
                            esp_wifi_sta_get_ap_info(&ap) == ESP_OK &&
                            strcmp(reinterpret_cast<const char*>(ap.ssid), ssid) == 0;
    if (token_only) {
        ESP_LOGI(TAG, "token-only setup: keeping DeskBot's Wi-Fi");
    } else if (already_on) {
        ESP_LOGI(TAG, "already on the network the app sent: keeping the connection");
        SetupStageSet("wifi");
        ble_server_send_pairing_status("wifi_connecting", session_generation);
        if (!RequireProvisioningPairingSession(session_generation)) return;
        ble_server_send_pairing_status("wifi_connected", session_generation);
        if (!RequireProvisioningPairingSession(session_generation)) return;
        UiSetStatus("wifi_connected");
        // The station is on it, so the saved entry already holds a password that works:
        // leave it alone. The app's password is never proven here (no join), and a
        // mistyped one would otherwise lock DeskBot out of its own network at reboot.
        // Only a network missing from the list is saved, and only if the password fits.
        if (wifi::SavedAuth(ssid) == WIFI_KNOWN_AUTH_UNKNOWN) {
            // The connected AP's own auth mode: no scan, which would drop the station.
            const bool asks = wifi::AuthmodeAsksPassword(static_cast<uint8_t>(ap.authmode));
            if (asks == (password && *password)) {
                st.wifi_before = wifi::SnapshotSaved();
                st.saved_ssid = ssid;
                SsidManager::GetInstance().AddSsid(ssid, password, ap.primary);
                st.wifi_saved = true;
            } else {
                ESP_LOGW(TAG, "not saving the app's password: it doesn't fit the network");
            }
        }
    }
    if (!token_only && !already_on) {
    SetupStageSet("wifi");
    ble_server_send_pairing_status("wifi_connecting", session_generation);
    if (!RequireProvisioningPairingSession(session_generation)) return;
    UiSetStatus("wifi_connecting");
    // The network's kind: the app's word for it when it sends one, else the device's
    // own scan with no password, secured with one. A network saved as secured stays so.
    wifi_known_auth_t saved = wifi::SavedAuth(ssid);
    wifi_known_auth_t kind = auth != WIFI_KNOWN_AUTH_UNKNOWN ? auth
                             : *password ? (saved == WIFI_KNOWN_AUTH_SAE ? WIFI_KNOWN_AUTH_SAE : WIFI_KNOWN_AUTH_PSK)
                             : saved == WIFI_KNOWN_AUTH_PSK || saved == WIFI_KNOWN_AUTH_SAE ? saved
                                                                                           : wifi::NetworkAuth(ssid);
    if (!wifi_known_auth_fits(kind, password) || !wifi::Joins(kind)) {
        ESP_LOGW(TAG, "%s: not joining it",
                 kind == WIFI_KNOWN_AUTH_UNKNOWN ? "no network by that name heard"
                 : !wifi::Joins(kind)            ? "this build can't join that kind of network"
                                                 : "the network and its password don't go together");
        SetupFailForSession("wifi", "wifi_failed",
                            kind == WIFI_KNOWN_AUTH_UNKNOWN ? "not_found" : "unsupported_security",
                            session_generation);
        return;
    }
    const char* reason = "";
    uint8_t channel = 0;
    if (!wifi::Join(ssid, password, kind, kWifiConnectTimeoutMs, &reason, &channel)) {
        SetupFailForSession("wifi", "wifi_failed", reason, session_generation);
        return;
    }
    if (!RequireProvisioningPairingSession(session_generation)) return;
    if (proxy) ESP_LOGW(TAG, "provision_v2 named a proxy: not supported here; ignored");

    ble_server_send_pairing_status("wifi_connected", session_generation);
    if (!RequireProvisioningPairingSession(session_generation)) return;
    UiSetStatus("wifi_connected");
    // The network joins the saved ones, first; a setup that doesn't commit puts them
    // back as they were.
    st.wifi_before = wifi::SnapshotSaved();
    st.saved_ssid = ssid;
    SsidManager::GetInstance().AddSsid(ssid, password, channel);
    st.wifi_saved = true;
    }  // joined a new network

    if (ota_url && *ota_url) ESP_LOGW(TAG, "provision_v2 named an update: no OTA in this build; ignored");

    if (!RequireProvisioningPairingSession(session_generation)) return;
    SetupStageSet("auth");
    // As the reference: the binding before the token pair (nullptr erases an earlier
    // one), so tokens are never stored beside a stale key. Phase 3 uses it for the
    // device-key Noise handshake when the VM asks for one.
    if (!SetDeviceKeyBinding(device_key)) {
        SetupFailForSession("auth", "error_storage", "", session_generation);
        return;
    }
    if (!AcceptPairingCredentials(access_token, refresh_token, username)) {
        SetupFailForSession("auth", "auth_failed", "", session_generation);
        return;
    }
    if (!SaveSetupEndpoints(api_url, api_url_v2, noise_host) || !SaveSetupVm(preferred_vm_id)) {
        SetupFailForSession("storage", "error_storage", "", session_generation);
        return;
    }

    if (!RequireProvisioningPairingSession(session_generation)) return;
    // auth_ok goes out only once the commit holds: a commit that fails reports the
    // failure, never success first.
    if (!CompleteSetupAndStopBle("provision", session_generation)) {
        SetupFailForSession("storage", "error_storage", "", session_generation);
        return;
    }
    st.committed = true;
    SetupStageSet("done");
    UiSetStatus("auth_ok");
    ESP_LOGI(TAG, "paired as %s", g_setup_node_id);
    std::function<void()> paired;
    {
        std::lock_guard<std::recursive_mutex> g(g_cb_mutex);
        paired = g_paired_cb;
    }
    if (paired) paired();
}

void OnProvision(const char* ssid, const char* password, wifi_known_auth_t auth, const char* access_token,
                 const char* refresh_token, const char* username, const char* ota_url, bool ota_force,
                 const char* api_url, const char* api_url_v2, const char* noise_host,
                 const network_proxy_config_t* proxy, const device_key_binding_t* device_key,
                 const char* preferred_vm_id, uint32_t session_generation) {
    (void)ota_force;
    if (session_generation == 0) return;
    if (!OperationGateTake(0, "BLE provision")) {
        ble_server_send_pairing_status("error_operation_in_progress", session_generation);
        return;
    }
    ProvisionState st;
    ProvisionWithGateHeld(st, ssid, password, auth, access_token, refresh_token, username, ota_url, api_url,
                          api_url_v2, noise_host, proxy, device_key, preferred_vm_id, session_generation);
    // done: a setup that saved its network and then didn't commit puts the saved
    // networks back; the station runs again either way.
    if (st.wifi_saved && !st.committed) wifi::PutBackSaved(st.wifi_before, st.saved_ssid);
    wifi::ResumeStation();
    OperationGateGive();
}

// ---- Wi-Fi scan (app.c) --------------------------------------------------------------

bool SendCachedScanToClient() {
    uint32_t session_generation = link_pairing_session_generation();
    if (!link_pairing_session_confirmed()) return false;

    auto* scan = static_cast<wifi::ScanEntry*>(calloc(kMaxScanResults, sizeof(wifi::ScanEntry)));
    if (!scan) return false;
    int n = wifi::CachedScan(scan, kMaxScanResults);

    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "wifi_scan_result");
    cJSON* arr = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        cJSON* e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "ssid", scan[i].ssid);
        cJSON_AddNumberToObject(e, "rssi", scan[i].rssi);
        cJSON_AddBoolToObject(e, "secure", wifi::AuthmodeAsksPassword(scan[i].auth_mode));
        cJSON_AddItemToArray(arr, e);
    }
    cJSON_AddItemToObject(root, "networks", arr);
    char* json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    free(scan);
    if (!json) return false;

    bool sent = ble_server_send_encrypted_json(json, session_generation);
    free(json);
    return sent;
}

bool SendCachedScanOrError() {
    if (!SendCachedScanToClient()) {
        ble_server_send_status("error_encryption_required");
        return false;
    }
    return true;
}

void ScanRefreshTask(void*) {
    int total = wifi::ScanAndMergeCache();
    unsigned completed_flags = g_scan_refresh_flags.exchange(0);
    if (total > 0) {
        ESP_LOGI(TAG, "scan refresh complete: %d cached", total);
        if (completed_flags & kScanRefreshReplyPending) (void)SendCachedScanToClient();
    } else {
        ESP_LOGI(TAG, "scan refresh cancelled or unavailable");
    }
    vTaskDelete(nullptr);
}

bool ScheduleScanRefresh(bool reply_requested, bool* joined) {
    unsigned requested_flags = kScanRefreshRunning;
    if (reply_requested) requested_flags |= kScanRefreshReplyPending;
    unsigned previous_flags = g_scan_refresh_flags.fetch_or(requested_flags);
    bool already_running = (previous_flags & kScanRefreshRunning) != 0;
    if (joined) *joined = already_running;
    if (already_running) {
        if (reply_requested) ESP_LOGI(TAG, "scan command joined active scan");
        return true;
    }
    if (xTaskCreate(ScanRefreshTask, "scan_rfsh", kTaskStack, nullptr, 4, nullptr) != pdPASS) {
        g_scan_refresh_flags.store(0);
        ESP_LOGE(TAG, "failed to start wifi scan task");
        return false;
    }
    return true;
}

void OnWifiScan() {
    if (!link_pairing_session_confirmed()) {
        (void)SendCachedScanOrError();
        return;
    }
    // Join an active scan; otherwise return the current cache and start a refresh. A
    // joined request receives the completed scan instead of an empty list.
    ESP_LOGI(TAG, "scan command received");
    bool joined = false;
    bool scheduled = ScheduleScanRefresh(true, &joined);
    if (!joined) (void)SendCachedScanOrError();
    if (!scheduled) ESP_LOGW(TAG, "wifi scan refresh unavailable");
}

// ---- Unpair / device info (app.c) ---------------------------------------------------

void FinishSetupResetWithGateHeld() {
    SetupWindowLockTake();
    AdvanceConfirmGenerationLocked();
    SetupWindowLockGive();
    UiSetStatus("unpaired");
    ble_server_send_status("unpaired");
    link_pairing_reset();
    // Every reset path (BLE unpair, Forget, a revoked token) ends here: the chat
    // session re-reads the (now erased) pairing and drops its VM, and so does the
    // Link control session.
    ChatPairingChanged();
    LinkPairingChanged();
}

bool ResetSetupWithGateHeld(const char* source) {
    ESP_LOGI(TAG, "%s - reset setup", source);
    SetupStageSet("reset");
    if (!ClearPairing()) {
        ESP_LOGE(TAG, "%s - setup deletion failed; reset aborted", source);
        UiSetStatus("error_storage");
        ble_server_send_status("error_storage");
        return false;
    }
    FinishSetupResetWithGateHeld();
    return true;
}

void OnUnpair() {
    if (!OperationGateTake(0, "BLE unpair")) {
        ble_server_send_status("error_operation_in_progress");
        return;
    }
    if (!ResetSetupWithGateHeld("BLE unpair")) {
        OperationGateGive();
        return;
    }
    // The encrypted session was erased by the reset, so do not leave mobile on a
    // connected-but-unusable GATT link. Disconnect cleanup resumes advertising.
    if (ble_server_has_connection()) {
        ble_server_disconnect_client();
    } else {
        OpenSetupWindow("BLE unpair");
    }
    OperationGateGive();
}

void OnGetDeviceInfo() {
    const esp_app_desc_t* desc = esp_app_get_description();
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "device_info");
    // The id a setup on this connection would take.
    cJSON_AddStringToObject(root, "node_id", g_setup_node_id);
    cJSON_AddStringToObject(root, "version", desc ? desc->version : "unknown");
    link_pairing_add_device_info(root);
    char build_sha[17] = {0};
    if (desc) {
        for (int i = 0; i < 8; i++) snprintf(build_sha + i * 2, 3, "%02x", desc->app_elf_sha256[i]);
    }
    cJSON_AddStringToObject(root, "build_sha", build_sha);
    char* json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json) {
        ble_server_send_chunked(json);
        free(json);
    }
}

const ble_callbacks_t kCallbacks = {
    .on_provision = OnProvision,
    .on_wifi_scan = OnWifiScan,
    .on_unpair = OnUnpair,
    .on_get_device_info = OnGetDeviceInfo,
    .on_client_connected = OnClientConnected,
    .on_client_disconnected = OnClientDisconnected,
    .on_pairing_client_finished = OnPairingClientFinished,
};

}  // namespace

const char* SetupNodeId() {
    EnsureInit();
    return g_setup_node_id;
}

const char* BleName() {
    EnsureInit();
    return g_ble_name;
}

void InitPairing(const std::string& sdk_token) {
    EnsureInit();
    memset(g_sdk_token, 0, sizeof(g_sdk_token));
    if (sdk_token.size() < sizeof(g_sdk_token)) memcpy(g_sdk_token, sdk_token.data(), sdk_token.size());
    const esp_app_desc_t* desc = esp_app_get_description();
    // Setup offers and commits the new-setup id (identity.h).
    // DeskBot has its own Wi-Fi setup, so the app may skip that step (token-only).
    link_pairing_set_gadget(LINK_WIFI_OPTIONAL, false);
    link_pairing_init(g_setup_node_id, g_device_id, g_mac, desc ? desc->version : "unknown",
                      g_sdk_token[0] ? g_sdk_token : nullptr);
    if (g_sdk_token[0]) {
        ESP_LOGI(TAG, "pairing carries the SDK token (%s)", Fingerprint(g_sdk_token).c_str());
    } else {
        ESP_LOGW(TAG, "no SDK token: pairing goes as far as the app's \"SDK token missing\" error");
    }
}

const ble_callbacks_t* Callbacks() { return &kCallbacks; }

void OpenSetupWindow(const char* reason) {
    if (SetupComplete()) {
        ESP_LOGI(TAG, "%s ignored; setup already complete", reason);
        return;
    }
    EnterAdvertisingState(reason);
}

void OnBleStopping() {
    SetupWindowLockTake();
    AdvanceConfirmGenerationLocked();
    const char* stage = g_setup_stage.load();
    if (strcmp(stage, "done") != 0 && strcmp(stage, "failed") != 0) SetupStageSet("idle");
    SetupWindowLockGive();
    UiSetBle("off");
}

bool ConfirmPress(int64_t pressed_after_us) {
    bool shown = PromptShown();
    bool waiting = link_pairing_confirmation_required();
    if ((!shown && !waiting) || !ble_server_has_connection()) return false;
    if (!shown || !waiting) {
        // The prompt isn't on show yet, or a new hello is still being answered: the
        // press confirms nothing.
        ESP_LOGI(TAG, "press didn't confirm (the prompt isn't on show, or its new hello is being answered)");
        return false;
    }
    uint32_t session_generation = link_pairing_confirm_active_session(pressed_after_us);
    if (session_generation) {
        ESP_LOGI(TAG, "press confirmed active pairing session");
        // The press usually comes from the UI task: pairing_confirmed's paced BLE
        // chunks go out on a worker instead (inline if there's no memory for one).
        if (xTaskCreate(NotifyPairingConfirmedTask, "pair_ok", kTaskStack,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(session_generation)), 5,
                        nullptr) != pdPASS) {
            NotifyPairingConfirmed(session_generation);
        }
        return true;
    }
    ESP_LOGI(TAG, "press didn't confirm (prompt not armed or expired, or the press began before it)");
    return false;
}

bool ResetSetup(const char* source) {
    EnsureInit();
    if (!OperationGateTake(pdMS_TO_TICKS(5000), source)) return false;
    bool ok = ResetSetupWithGateHeld(source);
    if (ok && ble_server_has_connection()) ble_server_disconnect_client();
    OperationGateGive();
    return ok;
}

bool GateTake(int wait_ms, const char* operation) {
    EnsureInit();
    return OperationGateTake(pdMS_TO_TICKS(wait_ms), operation);
}

void GateGive() { OperationGateGive(); }

bool ResetSetupGateHeld(const char* source) {
    EnsureInit();
    return ResetSetupWithGateHeld(source);
}

std::string StageText() {
    std::lock_guard<std::mutex> g(g_ui_mutex);
    char buf[160];
    snprintf(buf, sizeof(buf), "stage=%s status=%s ble=%s", g_setup_stage.load(), g_ui_status, g_ui_ble);
    return buf;
}

void SetPromptCallback(std::function<void(bool)> cb) {
    std::lock_guard<std::recursive_mutex> g(g_cb_mutex);
    g_prompt_cb = std::move(cb);
}

void SetPairedCallback(std::function<void()> cb) {
    std::lock_guard<std::recursive_mutex> g(g_cb_mutex);
    g_paired_cb = std::move(cb);
}

void SetBleUi(const char* state) { UiSetBle(state); }

void SetSetupDoneHook(std::function<void()> hook) {
    std::lock_guard<std::recursive_mutex> g(g_cb_mutex);
    g_done_hook = std::move(hook);
}

}  // namespace pet::muse::provision
