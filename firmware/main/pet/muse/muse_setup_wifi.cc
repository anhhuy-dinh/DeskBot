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
 * Modified for DeskBot: esp32/main/wifi_mgr.c join, scan-merge and failure-reason rules ported to C++ on xiaozhi WifiManager/SsidManager.
 */
// Wi-Fi for Muse Link setup (see muse_setup_wifi.h). The join rules, failure reasons
// and scan merging follow the Muse gadget SDK's esp32/main/wifi_mgr.c (Apache-2.0,
// components/MUSE_NOTICE.md); the radio is xiaozhi's (WifiManager, SsidManager).
#include "muse_setup_wifi.h"

#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "wifi_manager.h"

#define TAG "MuseWifi"

namespace pet::muse::wifi {
namespace {

constexpr size_t kSsidMax = 32;          // bytes in an 802.11 network name
constexpr uint16_t kScanMaxRecords = 40;
constexpr int kMaxInitialRetry = 3;
constexpr EventBits_t kBitGotIp = BIT0;
constexpr EventBits_t kBitFail = BIT1;

std::mutex g_radio;            // one scan or join at a time
bool g_paused = false;         // the station is paused by us (under g_radio)
ScanEntry* g_cache = nullptr;  // PSRAM, kMaxCachedScans entries
int g_cache_count = 0;
std::mutex g_cache_mutex;

// What a failed attempt's disconnect reason tells the person setting the device up,
// the more telling the higher (wifi_mgr.c join_failure_t).
enum JoinFailure : int {
    kFailureUnknown = 0,  // no attempt has ended: nothing heard back
    kFailureUnexplained,
    kFailureNotFound,
    kFailureUnsupportedSecurity,
    kFailureWrongPassword,
};

struct JoinState {
    EventGroupHandle_t events = nullptr;
    std::atomic<int> failure{kFailureUnknown};
    std::atomic<bool> associated{false};
    std::atomic<bool> connecting{false};
    int retry = 0;
};
JoinState g_join;

ScanEntry* Cache() {
    if (!g_cache) {
        g_cache = static_cast<ScanEntry*>(
            heap_caps_calloc(kMaxCachedScans, sizeof(ScanEntry), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!g_cache) g_cache = static_cast<ScanEntry*>(calloc(kMaxCachedScans, sizeof(ScanEntry)));
    }
    return g_cache;
}

// The kind of join that takes an AP of this auth mode (wifi_mgr.c ap_kind()).
wifi_known_auth_t ApKind(uint8_t authmode) {
    switch (authmode) {
        case WIFI_AUTH_OPEN:
            return WIFI_KNOWN_AUTH_OPEN;
        case WIFI_AUTH_OWE:
            return WIFI_KNOWN_AUTH_OWE;
        case WIFI_AUTH_WPA2_PSK:
        case WIFI_AUTH_WPA_WPA2_PSK:
        case WIFI_AUTH_WPA3_PSK:
        case WIFI_AUTH_WPA2_WPA3_PSK:
            return WIFI_KNOWN_AUTH_PSK;
        default:
            return WIFI_KNOWN_AUTH_UNKNOWN;
    }
}

int AuthRank(uint8_t authmode) { return authmode == WIFI_AUTH_OPEN ? 0 : authmode == WIFI_AUTH_OWE ? 1 : 2; }

JoinFailure JoinFailureOf(uint8_t reason) {
    switch (reason) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
            return kFailureNotFound;
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
            return kFailureUnsupportedSecurity;
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
            return kFailureWrongPassword;
        default:
            return kFailureUnexplained;
    }
}

const char* JoinFailureName(bool waited_out) {
    switch (g_join.failure.load()) {
        case kFailureNotFound:
            return "not_found";
        case kFailureUnsupportedSecurity:
            return "unsupported_security";
        case kFailureWrongPassword:
            return "wrong_password";
        default:
            break;
    }
    if (!waited_out) return "";
    if (g_join.associated.load()) return "no_ip";
    return g_join.failure.load() == kFailureUnknown ? "timeout" : "";
}

// Pauses xiaozhi's station (refused while its config AP is open) and starts the radio as a bare station.
// Under g_radio.
bool PauseStationLocked() {
    auto& wm = WifiManager::GetInstance();
    if (!wm.IsInitialized()) {
        ESP_LOGW(TAG, "Wi-Fi not initialized");
        return false;
    }
    // DeskBot's own Wi-Fi setup (config AP) is open: leave it be. Stopping it would end
    // that setup behind the UI's back and nothing here would bring it back.
    if (wm.IsConfigMode()) {
        ESP_LOGW(TAG, "DeskBot's Wi-Fi setup is open: no Muse scan or join");
        return false;
    }
    if (!g_paused) {
        wm.StopStation();
        g_paused = true;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_start: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

void ResumeStationLocked() {
    if (!g_paused) return;
    g_paused = false;
    esp_wifi_stop();
    if (!SsidManager::GetInstance().GetSsidList().empty()) {
        WifiManager::GetInstance().StartStation();
    }
}

// wifi_mgr_scan(): one entry per SSID (the strongest RSSI, the most demanding auth
// mode), hidden networks dropped. -1 when no scan ran. Under g_radio, station paused.
int ScanLocked(ScanEntry* out, int max_entries, const char* target_ssid) {
    if (target_ssid && strnlen(target_ssid, kSsidMax + 1) > kSsidMax) return 0;
    wifi_scan_config_t sc = {};
    sc.ssid = reinterpret_cast<uint8_t*>(const_cast<char*>(target_ssid));
    sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    esp_err_t err = esp_wifi_scan_start(&sc, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan_start failed: %s", esp_err_to_name(err));
        return -1;
    }
    uint16_t total = 0;
    esp_wifi_scan_get_ap_num(&total);
    ESP_LOGI(TAG, "scan complete, %d APs found", total);
    if (total == 0) return 0;
    uint16_t want = std::min(total, kScanMaxRecords);
    auto* recs = static_cast<wifi_ap_record_t*>(
        heap_caps_calloc(want, sizeof(wifi_ap_record_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!recs) {
        esp_wifi_clear_ap_list();
        return -1;
    }
    esp_wifi_scan_get_ap_records(&want, recs);
    int n = 0;
    for (int i = 0; i < want; i++) {
        const char* ssid = reinterpret_cast<const char*>(recs[i].ssid);
        if (ssid[0] == '\0') continue;
        int found = -1;
        for (int j = 0; j < n; j++) {
            if (strcmp(out[j].ssid, ssid) == 0) {
                found = j;
                break;
            }
        }
        if (found >= 0) {
            if (recs[i].rssi > out[found].rssi) out[found].rssi = recs[i].rssi;
            if (AuthRank(static_cast<uint8_t>(recs[i].authmode)) > AuthRank(out[found].auth_mode)) {
                out[found].auth_mode = static_cast<uint8_t>(recs[i].authmode);
            }
        } else if (n < max_entries) {
            ScanEntry& e = out[n++];
            strncpy(e.ssid, ssid, sizeof(e.ssid) - 1);
            e.ssid[sizeof(e.ssid) - 1] = '\0';
            e.rssi = recs[i].rssi;
            e.auth_mode = static_cast<uint8_t>(recs[i].authmode);
        }
    }
    free(recs);
    return n;
}

int CachedScanAuth(const char* ssid) {
    std::lock_guard<std::mutex> g(g_cache_mutex);
    ScanEntry* cache = Cache();
    for (int i = 0; cache && i < g_cache_count; i++) {
        if (strcmp(cache[i].ssid, ssid) == 0) return cache[i].auth_mode;
    }
    return -1;
}

// A scan for ssid alone (which a network hiding its name answers too). Under
// g_radio, station paused.
int ScanAuthLocked(const char* ssid) {
    ScanEntry seen[4];
    for (int tries = 0; tries < 8; tries++) {
        int n = ScanLocked(seen, 4, ssid);
        if (n < 0) {
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
        for (int i = 0; i < n; i++) {
            if (strcmp(seen[i].ssid, ssid) == 0) return seen[i].auth_mode;
        }
        return -1;
    }
    return -1;
}

wifi_known_auth_t HeardAs(int authmode) {
    wifi_known_auth_t kind = ApKind(static_cast<uint8_t>(authmode));
    return kind == WIFI_KNOWN_AUTH_UNKNOWN ? WIFI_KNOWN_AUTH_UNSUPPORTED : kind;
}

wifi_known_auth_t HeardKind(int a, int b) {
    if (a < 0 && b < 0) return WIFI_KNOWN_AUTH_UNKNOWN;
    wifi_known_auth_t ka = a >= 0 ? HeardAs(a) : WIFI_KNOWN_AUTH_OPEN;
    wifi_known_auth_t kb = b >= 0 ? HeardAs(b) : WIFI_KNOWN_AUTH_OPEN;
    bool no_password_a = ka == WIFI_KNOWN_AUTH_OPEN || ka == WIFI_KNOWN_AUTH_OWE;
    bool no_password_b = kb == WIFI_KNOWN_AUTH_OPEN || kb == WIFI_KNOWN_AUTH_OWE;
    if (!no_password_a) return ka;
    if (!no_password_b) return kb;
    return ka == WIFI_KNOWN_AUTH_OWE || kb == WIFI_KNOWN_AUTH_OWE ? WIFI_KNOWN_AUTH_OWE : WIFI_KNOWN_AUTH_OPEN;
}

void OnJoinEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        if (g_join.connecting.load()) {
            // Joined: the network is there and took the password.
            g_join.failure.store(kFailureUnknown);
            g_join.associated.store(true);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        auto* ev = static_cast<wifi_event_sta_disconnected_t*>(data);
        ESP_LOGW(TAG, "setup join: disconnected reason=%u", ev ? ev->reason : 0u);
        if (!g_join.connecting.load()) return;
        g_join.associated.store(false);
        int failure = ev ? JoinFailureOf(ev->reason) : 0;
        if (failure > g_join.failure.load()) g_join.failure.store(failure);
        if (g_join.retry < kMaxInitialRetry) {
            g_join.retry++;
            ESP_LOGI(TAG, "retry connect (%d/%d)", g_join.retry, kMaxInitialRetry);
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(g_join.events, kBitFail);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto* ev = static_cast<ip_event_got_ip_t*>(data);
        ESP_LOGI(TAG, "setup join: got IP " IPSTR, IP2STR(&ev->ip_info.ip));
        xEventGroupSetBits(g_join.events, kBitGotIp);
    }
}

}  // namespace

bool AuthmodeAsksPassword(uint8_t authmode) { return AuthRank(authmode) == 2; }

bool Joins(wifi_known_auth_t auth) {
#if CONFIG_ESP_WIFI_ENABLE_WPA3_OWE_STA
    constexpr bool kOweJoins = true;
#else
    constexpr bool kOweJoins = false;
#endif
    return auth == WIFI_KNOWN_AUTH_OPEN || auth == WIFI_KNOWN_AUTH_PSK || auth == WIFI_KNOWN_AUTH_SAE ||
           (auth == WIFI_KNOWN_AUTH_OWE && kOweJoins);
}

int ScanAndMergeCache() {
    std::lock_guard<std::mutex> radio(g_radio);
    auto* fresh = static_cast<ScanEntry*>(
        heap_caps_calloc(kMaxCachedScans, sizeof(ScanEntry), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!fresh) return 0;
    int n = -1;
    wifi_ap_record_t ap = {};
    if (!g_paused && WifiManager::GetInstance().IsConnected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        // DeskBot is online: never drop its connection for a scan. Offer the network it
        // is on (plus the cache); the app picks it, and provisioning keeps the link.
        strlcpy(fresh[0].ssid, reinterpret_cast<const char*>(ap.ssid), sizeof(fresh[0].ssid));
        fresh[0].rssi = ap.rssi;
        fresh[0].auth_mode = static_cast<uint8_t>(ap.authmode);
        n = 1;
        ESP_LOGI(TAG, "online: offering the current network instead of scanning");
    } else {
        n = PauseStationLocked() ? ScanLocked(fresh, kMaxCachedScans, nullptr) : -1;
        ResumeStationLocked();
    }
    if (n <= 0) {
        free(fresh);
        return 0;
    }
    int total = 0;
    {
        std::lock_guard<std::mutex> g(g_cache_mutex);
        ScanEntry* cache = Cache();
        for (int i = 0; cache && i < n; i++) {
            bool merged = false;
            for (int j = 0; j < g_cache_count; j++) {
                if (strcmp(fresh[i].ssid, cache[j].ssid) == 0) {
                    if (fresh[i].rssi > cache[j].rssi) cache[j].rssi = fresh[i].rssi;
                    // Secured stays secured (wifi_mgr.c).
                    if (AuthRank(fresh[i].auth_mode) > AuthRank(cache[j].auth_mode)) {
                        cache[j].auth_mode = fresh[i].auth_mode;
                    }
                    merged = true;
                    break;
                }
            }
            if (!merged && g_cache_count < kMaxCachedScans) cache[g_cache_count++] = fresh[i];
        }
        total = g_cache_count;
    }
    free(fresh);
    ESP_LOGI(TAG, "merged scan: %d fresh, %d cached total", n, total);
    return total;
}

int CachedScan(ScanEntry* out, int max_entries) {
    if (!out || max_entries <= 0) return 0;
    std::lock_guard<std::mutex> g(g_cache_mutex);
    ScanEntry* cache = Cache();
    if (!cache) return 0;
    int n = std::min(g_cache_count, max_entries);
    memcpy(out, cache, sizeof(ScanEntry) * n);
    return n;
}

wifi_known_auth_t NetworkAuth(const char* ssid) {
    if (!ssid || !*ssid || strnlen(ssid, kSsidMax + 1) > kSsidMax) return WIFI_KNOWN_AUTH_UNKNOWN;
    int cached = CachedScanAuth(ssid);
    wifi_known_auth_t picked = HeardKind(cached, -1);
    if (cached >= 0 && picked != WIFI_KNOWN_AUTH_OPEN && picked != WIFI_KNOWN_AUTH_OWE) return picked;
    std::lock_guard<std::mutex> radio(g_radio);
    int heard = PauseStationLocked() ? ScanAuthLocked(ssid) : -1;
    return HeardKind(heard, cached);
}

wifi_known_auth_t SavedAuth(const char* ssid) {
    for (const auto& item : SsidManager::GetInstance().GetSsidList()) {
        if (item.ssid == ssid) return item.password.empty() ? WIFI_KNOWN_AUTH_OPEN : WIFI_KNOWN_AUTH_PSK;
    }
    return WIFI_KNOWN_AUTH_UNKNOWN;
}

bool Join(const char* ssid, const char* password, wifi_known_auth_t auth, int timeout_ms, const char** reason,
          uint8_t* channel) {
    *reason = "";
    if (channel) *channel = 0;
    // A join this kind of network can't make never goes to the driver: a missing
    // password never joins whatever open access point has the name.
    if (!wifi_known_auth_fits(auth, password) || !Joins(auth)) {
        *reason = "unsupported_security";
        ESP_LOGW(TAG, "not joining: its kind of network and password don't go together, or this build can't join it");
        return false;
    }
    std::lock_guard<std::mutex> radio(g_radio);
    if (!PauseStationLocked()) {
        *reason = "timeout";
        return false;
    }
    if (!g_join.events) g_join.events = xEventGroupCreate();
    if (!g_join.events) return false;

    // The netif starts on WIFI_EVENT_STA_START, which PauseStationLocked()'s start has
    // already sent: restart the radio around its creation (as xiaozhi's WifiStation
    // creates it before esp_wifi_start()). A netif that never started has no lwIP input,
    // and the first received frame jumps to NULL.
    esp_wifi_stop();
    esp_netif_t* netif = esp_netif_create_default_wifi_sta();
    esp_err_t start_err = esp_wifi_start();
    if (start_err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_start: %s", esp_err_to_name(start_err));
        if (netif) esp_netif_destroy_default_wifi(netif);
        *reason = "timeout";
        return false;
    }
    esp_event_handler_instance_t wifi_handler = nullptr;
    esp_event_handler_instance_t ip_handler = nullptr;
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &OnJoinEvent, nullptr, &wifi_handler);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &OnJoinEvent, nullptr, &ip_handler);

    wifi_config_t wc = {};
    // The driver reads these arrays without a terminator, so a 32-byte SSID or a
    // 64-char PSK fills the whole field; wc is zeroed, so shorter ones stay padded.
    memcpy(wc.sta.ssid, ssid, strnlen(ssid, sizeof(wc.sta.ssid)));
    if (auth == WIFI_KNOWN_AUTH_PSK || auth == WIFI_KNOWN_AUTH_SAE) {
        memcpy(wc.sta.password, password, strnlen(password, sizeof(wc.sta.password)));
    }
    // The weakest access point the join takes (wifi_mgr.c): WPA2 or better with a
    // password, OWE alone for OWE, WPA3 alone (with PMF) for SAE.
    wc.sta.threshold.authmode = auth == WIFI_KNOWN_AUTH_OPEN  ? WIFI_AUTH_OPEN
                                : auth == WIFI_KNOWN_AUTH_OWE ? WIFI_AUTH_OWE
                                : auth == WIFI_KNOWN_AUTH_SAE ? WIFI_AUTH_WPA3_PSK
                                                              : WIFI_AUTH_WPA2_PSK;
#if CONFIG_ESP_WIFI_ENABLE_WPA3_OWE_STA
    wc.sta.owe_enabled = auth == WIFI_KNOWN_AUTH_OWE;
#endif
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = auth == WIFI_KNOWN_AUTH_SAE;
    wc.sta.listen_interval = 10;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    g_join.retry = 0;
    g_join.failure.store(kFailureUnknown);
    g_join.associated.store(false);
    xEventGroupClearBits(g_join.events, kBitGotIp | kBitFail);
    g_join.connecting.store(true);

    bool connected = false;
    bool waited_out = false;
    esp_err_t err = ESP_OK;
    for (int i = 0; i < 30; i++) {
        err = esp_wifi_set_config(WIFI_IF_STA, &wc);
        if (err != ESP_ERR_WIFI_STATE) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi join start failed: %s", esp_err_to_name(err));
    } else {
        EventBits_t bits = xEventGroupWaitBits(g_join.events, kBitGotIp | kBitFail, pdFALSE, pdFALSE,
                                               pdMS_TO_TICKS(timeout_ms));
        connected = (bits & kBitGotIp) != 0;
        waited_out = (bits & (kBitGotIp | kBitFail)) == 0;
        if (connected && channel) {
            wifi_ap_record_t ap = {};
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) *channel = ap.primary;
        }
    }
    g_join.connecting.store(false);
    *reason = connected ? "" : JoinFailureName(waited_out);
    if (!connected && **reason) ESP_LOGW(TAG, "join failed: %s", *reason);
    memset(&wc, 0, sizeof(wc));

    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    if (wifi_handler) esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_handler);
    if (ip_handler) esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_handler);
    esp_wifi_stop();
    if (netif) esp_netif_destroy_default_wifi(netif);
    return connected;
}

void ResumeStation() {
    std::lock_guard<std::mutex> radio(g_radio);
    ResumeStationLocked();
}

std::vector<SsidItem> SnapshotSaved() { return SsidManager::GetInstance().GetSsidList(); }

void PutBackSaved(const std::vector<SsidItem>& before, const std::string& added_ssid) {
    auto& sm = SsidManager::GetInstance();
    auto old = std::find_if(before.begin(), before.end(), [&](const SsidItem& i) { return i.ssid == added_ssid; });
    if (old != before.end()) {
        sm.AddSsid(old->ssid, old->password, old->channel);  // the password it had
    } else {
        const auto& now = sm.GetSsidList();
        for (size_t i = 0; i < now.size(); ++i) {
            if (now[i].ssid == added_ssid) {
                sm.RemoveSsid(static_cast<int>(i));
                break;
            }
        }
    }
    // A full list dropped its last network for the new one: add it back.
    const auto& now = sm.GetSsidList();
    for (const auto& item : before) {
        bool there = std::any_of(now.begin(), now.end(), [&](const SsidItem& i) { return i.ssid == item.ssid; });
        if (!there) {
            sm.AddSsid(item.ssid, item.password, item.channel);
            break;
        }
    }
    ESP_LOGI(TAG, "saved Wi-Fi networks put back");
}

}  // namespace pet::muse::wifi
