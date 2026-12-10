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
 * Modified for DeskBot: esp32/main/app.c's control-session upkeep for a Wi-Fi Link
 * (noise_ctrl_init at boot, connect_vm_target / muse_keep_vm_session, the
 * on_ws_control_status reactions to ws_auth_failed, ws_refresh_needed and
 * ws_unpaired), ported to C++ onto muse_store RAM copies, muse_account and xiaozhi
 * Wi-Fi, on a keeper task with a PSRAM stack.
 */
// DeskBot's side of the Muse Link control session (see muse_control.h).
#include "muse_control.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#include <wifi_manager.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "chat/muse_link.h"
#include "control/noise_control.h"
#include "device_key.h"
}
#include "muse_account.h"
#include "muse_provision.h"
#include "muse_store.h"

#define TAG "MuseLink"

namespace pet::muse {
namespace {

// muse_keep_vm_session()'s retry bounds (MUSE_VM_RETRY_MIN_US / _MAX_US in app.c).
constexpr int64_t kRetryMinUs = 5LL * 1000 * 1000;
constexpr int64_t kRetryMaxUs = 60LL * 1000 * 1000;
constexpr int kTickMs = 1000;
constexpr uint32_t kKeeperStack = 6144;

enum class Keeper : int { kStarting, kNotPaired, kNoWifi, kFetching, kRunning, kWaiting, kUnpaired };

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
std::atomic<bool> g_started{false};
std::atomic<bool> g_linked{false};
std::atomic<uint32_t> g_pairing_gen{0};
char g_node[64];          // under g_lock
char g_name[64];          // set once, before the keeper starts
char g_last_error[48];    // under g_lock: why the keeper's last start failed

// From the session task (noise_ctrl's status callback): flags only.
std::atomic<bool> g_up{false};           // ws_connected since the keeper last looked
std::atomic<bool> g_refresh{false};      // ws_auth_failed / ws_refresh_needed
std::atomic<bool> g_unpaired{false};     // ws_unpaired, for the keeper
std::atomic<bool> g_server_unpaired{false};  // ...and then for the pet (TakeServerUnpaired)

std::atomic<int> g_state{static_cast<int>(Keeper::kStarting)};
std::atomic<int64_t> g_next_try_us{0};
std::atomic<uint32_t> g_starts{0};

// voice_hatch_refresh()'s counterpart: the pairing state and node id, into RAM.
void RefreshFromStore() {
    std::string node = NodeId();
    if (node.empty()) node = provision::SetupNodeId();  // identity_node_id()
    bool linked = SetupComplete();
    portENTER_CRITICAL(&g_lock);
    strlcpy(g_node, node.c_str(), sizeof(g_node));
    portEXIT_CRITICAL(&g_lock);
    g_linked = linked;
}

void SetLastError(const char* why) {
    portENTER_CRITICAL(&g_lock);
    strlcpy(g_last_error, why, sizeof(g_last_error));
    portEXIT_CRITICAL(&g_lock);
}

// on_ws_control_status(), on the session task: it must not block, so the keeper acts.
void OnStatus(const char* status) {
    if (strcmp(status, "ws_connected") == 0) {
        g_up = true;
    } else if (strcmp(status, "ws_unpaired") == 0) {
        ESP_LOGW(TAG, "server sent node.unpaired");
        g_unpaired = true;
    } else if (strcmp(status, "ws_auth_failed") == 0 || strcmp(status, "ws_refresh_needed") == 0) {
        ESP_LOGW(TAG, "control session needs fresh VM credentials: %s", status);
        g_refresh = true;
    }
}

int64_t Jittered(int64_t us) {
    int64_t quarter = us / 4;
    return us + (quarter ? static_cast<int64_t>(esp_random() % (static_cast<uint32_t>(quarter) + 1)) : 0);
}

// connect_preferred_vm_with_gate_held() + connect_vm_target(): the VM the chat session
// also picks (vm_connect.h's choice), its token and the device's Noise host, then the
// session. False when nothing started.
bool Connect(uint32_t gen) {
    char vm_id[128];
    char vm_name[64];
    char host[MUSE_DEVICE_HOST_MAX + 1];
    char* token = nullptr;
    muse_device_auth_t auth;
    bool ok = account::HatchVmCredentials("", vm_id, sizeof(vm_id), vm_name, sizeof(vm_name), &token, host,
                                          sizeof(host), &auth);
    bool keyless = auth.mode == MUSE_DEVICE_AUTH_KEYLESS;
    device_key_wipe(&auth, sizeof(auth));
    if (!ok) {
        SetLastError("no VM or token (see MuseAccount log)");
    } else if (!keyless) {
        // The ported session has only the keyless handshake (no device-key auth in
        // this build); a keyed device never falls back to it.
        SetLastError("device key binding: unsupported");
        ok = false;
    } else if (gen != g_pairing_gen.load() || !g_linked) {
        SetLastError("pairing changed");
        ok = false;
    }
    if (ok) {
        char node[sizeof(g_node)];
        portENTER_CRITICAL(&g_lock);
        memcpy(node, g_node, sizeof(node));
        portEXIT_CRITICAL(&g_lock);
        std::string ssid = WifiManager::GetInstance().GetSsid();
        noise_ctrl_disconnect();  // the old session (if any) is gone before the host changes
        noise_ctrl_set_host(host);
        noise_ctrl_set_node_id(node);
        ok = noise_ctrl_connect(vm_id, token, ssid.empty() ? nullptr : ssid.c_str());
        if (ok) {
            g_starts++;
            ESP_LOGI(TAG, "control session started: VM %s, node %s", vm_id, node);
        } else {
            SetLastError("session task didn't start");
        }
    }
    if (token) {
        device_key_wipe(token, strlen(token));
        free(token);
    }
    return ok;
}

// app.c's heartbeat (muse_keep_vm_session) and on_ws_control_status's follow-ups: start
// the session when paired and on Wi-Fi, refetch the VM and token when it can't start or
// the edge refused them, end it when the pairing goes.
void KeeperTask(void*) {
    uint32_t seen_gen = g_pairing_gen.load();
    int64_t backoff = kRetryMinUs;
    int64_t next_try = 0;
    bool unpaired = false;  // the server unpaired us: no new session until the pairing changes
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kTickMs));
        uint32_t gen = g_pairing_gen.load();
        if (gen != seen_gen) {
            // forget_vm_session(): whose VM and token the device uses changed.
            seen_gen = gen;
            noise_ctrl_forget();
            g_refresh = false;
            g_up = false;
            g_unpaired = false;  // an old session's node.unpaired never forgets the new pairing
            backoff = kRetryMinUs;
            next_try = 0;
            unpaired = false;
        }
        if (g_unpaired.exchange(false)) {
            // ws_unpaired_task(): the session ends here; the pet erases the pairing
            // (TakeServerUnpaired), which changes it.
            noise_ctrl_forget();
            g_server_unpaired = true;
            unpaired = true;
        }
        if (unpaired) {
            g_state = static_cast<int>(Keeper::kUnpaired);
            continue;
        }
        if (g_up.exchange(false)) backoff = kRetryMinUs;  // reset_device_rejected_refresh()
        if (!g_linked) {
            if (noise_ctrl_is_running()) noise_ctrl_forget();
            g_state = static_cast<int>(Keeper::kNotPaired);
            continue;
        }
        if (!WifiManager::GetInstance().IsConnected()) {
            // A running session keeps retrying by itself (it backs off to 15 s).
            if (!noise_ctrl_is_running()) {
                g_state = static_cast<int>(Keeper::kNoWifi);
                next_try = 0;
            }
            continue;
        }
        bool refresh = g_refresh.load();
        if (noise_ctrl_is_running() && !refresh) {
            g_state = static_cast<int>(Keeper::kRunning);
            continue;
        }
        int64_t now = esp_timer_get_time();
        if (now < next_try) {
            g_state = static_cast<int>(Keeper::kWaiting);
            continue;
        }
        g_refresh = false;
        g_state = static_cast<int>(Keeper::kFetching);
        // A refused token is refetched; so is a start that failed. Either way the next
        // try waits, so a VM that keeps refusing is asked at most once a minute.
        bool ok = Connect(gen);
        int64_t wait = Jittered(backoff);
        next_try = esp_timer_get_time() + wait;
        g_next_try_us = next_try;
        backoff = backoff * 2 > kRetryMaxUs ? kRetryMaxUs : backoff * 2;
        if (!ok) ESP_LOGW(TAG, "no control session; retrying in %llds", static_cast<long long>(wait / 1000000));
        g_state = static_cast<int>(ok ? Keeper::kRunning : Keeper::kWaiting);
    }
}

const char* KeeperText(Keeper k) {
    switch (k) {
        case Keeper::kStarting: return "starting";
        case Keeper::kNotPaired: return "not paired";
        case Keeper::kNoWifi: return "waiting for Wi-Fi";
        case Keeper::kFetching: return "fetching VM";
        case Keeper::kRunning: return "session running";
        case Keeper::kWaiting: return "waiting to retry";
        case Keeper::kUnpaired: return "unpaired by server";
    }
    return "?";
}

std::string Age(int64_t then_us, int64_t now_us) {
    if (!then_us) return "never";
    char buf[24];
    snprintf(buf, sizeof(buf), "%llds ago", static_cast<long long>((now_us - then_us) / 1000000));
    return buf;
}

}  // namespace

void StartLink() {
    RefreshFromStore();
    if (g_started.exchange(true)) {
        g_pairing_gen.fetch_add(1);
        return;
    }
    // DeskBot: the app shows this name (the reference sends identity_ble_name()). The
    // BLE name stays MuseGadget-XXXXXX so the app still finds the device for setup.
    snprintf(g_name, sizeof(g_name), "DeskBot");
    char node[sizeof(g_node)];
    portENTER_CRITICAL(&g_lock);
    memcpy(node, g_node, sizeof(node));
    portEXIT_CRITICAL(&g_lock);
    noise_ctrl_init(node, g_name, OnStatus);
    // PSRAM stack (it never touches flash: the pairing is in RAM, and HatchVmCredentials
    // reads NVS on its own internal-RAM helper task); core 1, below the chat session.
    if (xTaskCreatePinnedToCoreWithCaps(KeeperTask, "muse_link", kKeeperStack, nullptr, 2, nullptr, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "keeper task didn't start");
        g_started = false;
        return;
    }
    ESP_LOGI(TAG, "Link control started (%s)", g_linked ? "paired" : "not paired");
}

void LinkPairingChanged() {
    RefreshFromStore();
    g_pairing_gen.fetch_add(1);
}

bool LinkStarted() { return g_started; }

bool TakeServerUnpaired() { return g_server_unpaired.exchange(false); }

void RearmServerUnpaired() { g_server_unpaired = true; }

bool LinkPing() { return g_started && noise_ctrl_ping(); }

std::string LinkStatusLine() {
    if (!g_started) return "link not started";
    noise_ctrl_link_status_t st;
    noise_ctrl_link_status(&st);
    int64_t now = esp_timer_get_time();
    Keeper k = static_cast<Keeper>(g_state.load());
    char err[sizeof(g_last_error)];
    portENTER_CRITICAL(&g_lock);
    memcpy(err, g_last_error, sizeof(err));
    portEXIT_CRITICAL(&g_lock);
    char host[MUSE_DEVICE_HOST_MAX + 1];
    if (!noise_ctrl_get_host(host, sizeof(host))) host[0] = '\0';

    std::string line = KeeperText(k);
    if (k == Keeper::kWaiting) {
        int64_t left = g_next_try_us.load() - now;
        char buf[32];
        snprintf(buf, sizeof(buf), " (next in %llds)", static_cast<long long>(left > 0 ? left / 1000000 : 0));
        line += buf;
    }
    if (err[0] && k != Keeper::kRunning) {
        line += ", last start failed: ";
        line += err;
    }
    line += "\nsession: ";
    line += st.connected ? "connected" : st.running ? "connecting" : "stopped";
    line += st.registered ? ", registered" : st.register_rejected ? ", register rejected" : ", not registered";
    if (st.vm_id[0]) {
        line += ", vm ";
        line += st.vm_id;
    }
    line += ", host ";
    line += host;
    char buf[160];
    snprintf(buf, sizeof(buf), "\nup %s, last rx %s, last ping %s, last heartbeat %s",
             st.connected ? Age(st.up_since_us, now).c_str() : "-", Age(st.last_rx_us, now).c_str(),
             Age(st.last_ws_ping_us, now).c_str(), Age(st.last_heartbeat_us, now).c_str());
    line += buf;
    snprintf(buf, sizeof(buf), "\nsessions %u (reconnects %u), keeper starts %u, failed attempts %u",
             static_cast<unsigned>(st.sessions), static_cast<unsigned>(st.sessions ? st.sessions - 1 : 0),
             static_cast<unsigned>(g_starts.load()), static_cast<unsigned>(st.failed_attempts));
    line += buf;
    if (st.last_end[0]) {
        line += ", last end: ";
        line += st.last_end;
    }
    return line;
}

std::string LinkShortStatus() {
    if (!g_started) return "not started";
    noise_ctrl_link_status_t st;
    noise_ctrl_link_status(&st);
    if (st.connected) return st.registered ? "connected, registered" : "connected, registering";
    return KeeperText(static_cast<Keeper>(g_state.load()));
}

}  // namespace pet::muse
