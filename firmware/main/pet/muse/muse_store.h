// Muse credentials in NVS (namespace "muse"). Secrets are never logged: only their
// length and a short SHA-256 prefix (Fingerprint).
//
// Keys follow the Muse gadget SDK's config_store.c, so the pairing port reads like
// the reference: sdk_token, access_token, refresh_token, tok_exp (unsigned decimal
// unix seconds), username, api_url, api_url_v2, noise_host, setup_vm (provision_v2's
// preferred_vm_id), node_id, setup_complete ("1").
#pragma once

#include <cstdint>
#include <string>

extern "C" {
#include "device_key.h"  // verbatim Muse C header, no C++ guards
}

namespace pet::muse {

// The Muse Gadgets SDK token ("mgst_..."), from gadgets.muse.ai. Set at run time over
// the USB console (`muse token <t>`); never built into the firmware.
bool SetSdkToken(const std::string& token);
std::string SdkToken();  // empty when none is stored
bool ClearSdkToken();

// "48 chars, sha256 9290cc7d" (or "none").
std::string Fingerprint(const std::string& secret);

// ---- Pairing credentials (written by Link setup, muse_provision.cc) ----

// The device token pair, in one go: refresh_token, access_token, then tok_exp
// (expires_at 0 erases it). On a failed write both tokens are erased again.
bool StoreTokenPair(const std::string& access_token, const std::string& refresh_token,
                    uint64_t expires_at = 0);
std::string AccessToken();
std::string RefreshToken();
uint64_t TokenExpiresAt();  // unix seconds, 0 when unknown

// Each setter erases its key when given "".
bool SetUsername(const std::string& username);
std::string Username();
bool SetApiUrl(const std::string& url);
std::string ApiUrl();
bool SetApiUrlV2(const std::string& url);
std::string ApiUrlV2();
bool SetNoiseHost(const std::string& host);
std::string NoiseHost();
bool SetPreferredVmId(const std::string& vm_id);
std::string PreferredVmId();
bool SetNodeId(const std::string& node_id);
std::string NodeId();

// provision_v2's optional device key (dev_key, dev_key_id, bound_vm_id,
// bound_vm_kind, as the reference's config_store.c). nullptr: setup without one, so
// any earlier binding is erased. On a failed write the partial binding is erased.
bool SetDeviceKeyBinding(const device_key_binding_t* binding);
bool HasDeviceKeyBinding();
// config_device_key_state() + config_get_device_key/_id/bound_vm: ABSENT (no key),
// PRESENT (*out filled), UNUSABLE (some of it stored but not readable or valid: such a
// device connects nowhere rather than falling back to the keyless handshake). *out is
// wiped unless PRESENT; the caller wipes it after use (device_key_wipe).
enum class DeviceKeyState { kAbsent, kPresent, kUnusable };
DeviceKeyState LoadDeviceKeyBinding(device_key_binding_t* out);
// Keep Bluetooth on after pairing (key ble_keep; on unless set to "0").
bool SetKeepBle(bool on);
bool KeepBle();
bool MarkSetupComplete();
bool SetupComplete();

// Erases every pairing key (tokens, endpoints, VM, node id, device key, then the setup marker
// last) and verifies they are gone. The SDK token stays.
bool ClearPairing();

}  // namespace pet::muse
