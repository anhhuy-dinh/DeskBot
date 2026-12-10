// Wi-Fi for Muse Link setup: the parts of the Muse gadget SDK's wifi_mgr.c that
// provision_v2 and wifi_scan need (scan cache, a network's kind, a join that says why
// it failed), on top of xiaozhi's WifiManager/SsidManager.
//
// xiaozhi's station consumes scan results and joins only saved networks, so every
// scan or setup join pauses it (as pet_debug.cc's PrintScan does) and ResumeStation()
// starts it again with the saved networks. All calls are serialized; any task but the
// Wi-Fi event task. Passwords are never logged.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ssid_manager.h"
#include "wifi_known_auth.h"

namespace pet::muse::wifi {

struct ScanEntry {
    char ssid[33];
    int8_t rssi;
    uint8_t auth_mode;  // wifi_auth_mode_t of the network's most demanding access point
};

constexpr int kMaxCachedScans = 25;

// wifi_mgr_scan_and_merge_cache(): a full scan merged into the cache (entries are
// never dropped; RSSI and "asks for a password" only go up). The new cache size, or
// 0 when no scan completed.
int ScanAndMergeCache();
// wifi_mgr_get_cached_scan().
int CachedScan(ScanEntry* out, int max_entries);

// wifi_mgr_authmode_asks_password().
bool AuthmodeAsksPassword(uint8_t authmode);
// wifi_mgr_joins(): the kinds of network a setup join takes.
bool Joins(wifi_known_auth_t auth);
// wifi_mgr_network_auth(): what the cache, else a scan for the name, heard.
wifi_known_auth_t NetworkAuth(const char* ssid);

// The kind SsidManager's record implies (a password: secured, none: open); UNKNOWN
// when the network isn't saved.
wifi_known_auth_t SavedAuth(const char* ssid);

// wifi_mgr_connect() for setup: joins ssid with the station paused, waits up to
// timeout_ms for an address, then leaves the network again (the station rejoins it
// from the saved list at ResumeStation()). On failure *reason is
// wifi_mgr_last_join_failure()'s word ("not_found", "wrong_password",
// "unsupported_security", "no_ip", "timeout" or ""). *channel: the AP's channel.
bool Join(const char* ssid, const char* password, wifi_known_auth_t auth, int timeout_ms, const char** reason,
          uint8_t* channel);

// Starts xiaozhi's station again after a scan or join paused it (no-op otherwise).
void ResumeStation();

// The saved networks before a setup adds its own, and putting them back.
std::vector<SsidItem> SnapshotSaved();
void PutBackSaved(const std::vector<SsidItem>& before, const std::string& added_ssid);

}  // namespace pet::muse::wifi
