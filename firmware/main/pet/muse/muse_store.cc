#include "muse_store.h"

#include <esp_log.h>
#include <nvs.h>
#include <psa/crypto.h>

#include <cctype>
#include <cstdio>

#define TAG "MuseStore"

namespace pet::muse {
namespace {

constexpr const char* kNamespace = "muse";
constexpr const char* kSdkTokenKey = "sdk_token";

bool ValidSdkToken(const std::string& t) {
    if (t.size() < 20 || t.size() > 128 || t.rfind("mgst_", 0) != 0) return false;
    for (char c : t) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return false;
    }
    return true;
}

bool WriteString(const char* key, const std::string* value) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = value ? nvs_set_str(h, key, value->c_str()) : nvs_erase_key(h, key);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

std::string ReadString(const char* key) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return {};
    size_t len = 0;
    std::string out;
    if (nvs_get_str(h, key, nullptr, &len) == ESP_OK && len > 1) {
        out.resize(len);
        if (nvs_get_str(h, key, out.data(), &len) == ESP_OK) {
            out.resize(len - 1);
        } else {
            out.clear();
        }
    }
    nvs_close(h);
    return out;
}

bool KeyAbsent(const char* key) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(kNamespace, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK) return false;
    size_t len = 0;
    err = nvs_get_str(h, key, nullptr, &len);
    nvs_close(h);
    return err == ESP_ERR_NVS_NOT_FOUND;
}

// Writes value, or erases the key for "".
bool WriteOrErase(const char* key, const std::string& value) {
    return WriteString(key, value.empty() ? nullptr : &value);
}

constexpr const char* kSetupCompleteKey = "setup_complete";
constexpr const char* kTokenExpiresKey = "tok_exp";

}  // namespace

bool SetSdkToken(const std::string& token) {
    if (!ValidSdkToken(token)) {
        ESP_LOGW(TAG, "not an SDK token (%u chars)", (unsigned)token.size());
        return false;
    }
    bool ok = WriteString(kSdkTokenKey, &token);
    ESP_LOGI(TAG, "SDK token %s: %s", ok ? "stored" : "NOT stored", Fingerprint(token).c_str());
    return ok;
}

std::string SdkToken() {
    std::string t = ReadString(kSdkTokenKey);
    return ValidSdkToken(t) ? t : std::string();
}

bool ClearSdkToken() { return WriteString(kSdkTokenKey, nullptr); }

std::string Fingerprint(const std::string& secret) {
    if (secret.empty()) return "none";
    uint8_t hash[32];
    size_t hash_len = 0;
    char buf[48];
    if (psa_crypto_init() != PSA_SUCCESS ||
        psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t*>(secret.data()), secret.size(), hash,
                         sizeof(hash), &hash_len) != PSA_SUCCESS) {
        snprintf(buf, sizeof(buf), "%u chars", (unsigned)secret.size());
        return buf;
    }
    snprintf(buf, sizeof(buf), "%u chars, sha256 %02x%02x%02x%02x", (unsigned)secret.size(), hash[0], hash[1],
             hash[2], hash[3]);
    return buf;
}

bool StoreTokenPair(const std::string& access_token, const std::string& refresh_token, uint64_t expires_at) {
    if (access_token.empty() || refresh_token.empty()) return false;
    bool ok = WriteString("refresh_token", &refresh_token);
    ok = WriteString("access_token", &access_token) && ok;
    if (ok) {
        const std::string exp = expires_at ? std::to_string(expires_at) : std::string();
        ok = WriteOrErase(kTokenExpiresKey, exp);
    }
    if (!ok) {
        WriteString("access_token", nullptr);
        WriteString("refresh_token", nullptr);
        WriteString(kTokenExpiresKey, nullptr);
    }
    ESP_LOGI(TAG, "token pair %s (access %s, refresh %s)", ok ? "stored" : "NOT stored",
             Fingerprint(access_token).c_str(), Fingerprint(refresh_token).c_str());
    return ok;
}

std::string AccessToken() { return ReadString("access_token"); }
std::string RefreshToken() { return ReadString("refresh_token"); }

uint64_t TokenExpiresAt() {
    std::string s = ReadString(kTokenExpiresKey);
    if (s.empty() || s.size() > 20) return 0;
    uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return 0;
        uint64_t d = static_cast<uint64_t>(c - '0');
        if (v > (UINT64_MAX - d) / 10u) return 0;
        v = v * 10u + d;
    }
    return v;
}

bool SetUsername(const std::string& username) { return WriteOrErase("username", username); }
std::string Username() { return ReadString("username"); }
bool SetApiUrl(const std::string& url) { return WriteOrErase("api_url", url); }
std::string ApiUrl() { return ReadString("api_url"); }
bool SetApiUrlV2(const std::string& url) { return WriteOrErase("api_url_v2", url); }
std::string ApiUrlV2() { return ReadString("api_url_v2"); }
bool SetNoiseHost(const std::string& host) { return WriteOrErase("noise_host", host); }
std::string NoiseHost() { return ReadString("noise_host"); }
bool SetPreferredVmId(const std::string& vm_id) { return WriteOrErase("setup_vm", vm_id); }
std::string PreferredVmId() { return ReadString("setup_vm"); }
bool SetNodeId(const std::string& node_id) { return WriteOrErase("node_id", node_id); }
std::string NodeId() { return ReadString("node_id"); }

bool MarkSetupComplete() {
    const std::string one = "1";
    return WriteString(kSetupCompleteKey, &one);
}

bool SetupComplete() { return ReadString(kSetupCompleteKey) == "1"; }

bool SetKeepBle(bool on) {
    const std::string v = on ? "1" : "0";
    return WriteString("ble_keep", &v);
}

bool KeepBle() { return ReadString("ble_keep") != "0"; }

namespace {
const char* const kDeviceKeyKeys[] = {"dev_key", "dev_key_id", "bound_vm_id", "bound_vm_kind"};

bool ClearDeviceKeyBinding() {
    bool ok = true;
    for (const char* key : kDeviceKeyKeys) ok = WriteString(key, nullptr) && ok;
    for (const char* key : kDeviceKeyKeys) ok = KeyAbsent(key) && ok;
    return ok;
}
}  // namespace

bool SetDeviceKeyBinding(const device_key_binding_t* binding) {
    if (!binding) return ClearDeviceKeyBinding();
    device_vm_kind_t parsed = DEVICE_VM_KIND_NONE;
    if (!device_vm_kind_parse(binding->vm_kind_name, &parsed) || parsed != binding->vm_kind ||
        !device_key_vm_id_valid(binding->vm_id)) {
        return false;
    }
    char key_b64[DEVICE_KEY_B64_LEN(DEVICE_KEY_BYTES) + 1];
    char key_id_b64[DEVICE_KEY_B64_LEN(DEVICE_KEY_ID_BYTES) + 1];
    bool ok = device_key_b64_encode(binding->key, DEVICE_KEY_BYTES, key_b64, sizeof(key_b64)) &&
              device_key_b64_encode(binding->key_id, DEVICE_KEY_ID_BYTES, key_id_b64, sizeof(key_id_b64));
    if (ok) {
        const std::string kind = binding->vm_kind_name, vm = binding->vm_id, id = key_id_b64;
        std::string key = key_b64;
        ok = WriteString("bound_vm_kind", &kind) && WriteString("bound_vm_id", &vm) &&
             WriteString("dev_key_id", &id) && WriteString("dev_key", &key);
        device_key_wipe(key.data(), key.size());
    }
    device_key_wipe(key_b64, sizeof(key_b64));
    if (!ok) {
        ESP_LOGE(TAG, "device key write failed; clearing partial binding");
        ClearDeviceKeyBinding();
        return false;
    }
    char hint[DEVICE_KEY_ID_HINT_LEN + 1];
    device_key_id_hint(binding->key_id, hint);
    ESP_LOGI(TAG, "device key stored (key_id_hint=%s), bound to %s VM", hint, binding->vm_kind_name);
    return true;
}

bool HasDeviceKeyBinding() { return !ReadString("dev_key").empty(); }

DeviceKeyState LoadDeviceKeyBinding(device_key_binding_t* out) {
    device_key_wipe(out, sizeof(*out));
    bool any = false;
    for (const char* key : kDeviceKeyKeys) any = any || !KeyAbsent(key);
    if (!any) return DeviceKeyState::kAbsent;
    std::string key = ReadString("dev_key");
    std::string id = ReadString("dev_key_id");
    std::string vm = ReadString("bound_vm_id");
    std::string kind = ReadString("bound_vm_kind");
    bool ok = key.size() == DEVICE_KEY_B64_LEN(DEVICE_KEY_BYTES) &&
              id.size() == DEVICE_KEY_B64_LEN(DEVICE_KEY_ID_BYTES) && device_key_vm_id_valid(vm.c_str()) &&
              kind.size() <= DEVICE_VM_KIND_NAME_MAX && device_vm_kind_parse(kind.c_str(), &out->vm_kind) &&
              device_key_b64_decode(key.c_str(), out->key, DEVICE_KEY_BYTES) &&
              device_key_b64_decode(id.c_str(), out->key_id, DEVICE_KEY_ID_BYTES);
    device_key_wipe(key.data(), key.size());
    if (ok) {
        snprintf(out->vm_id, sizeof(out->vm_id), "%s", vm.c_str());
        snprintf(out->vm_kind_name, sizeof(out->vm_kind_name), "%s", kind.c_str());
        return DeviceKeyState::kPresent;
    }
    device_key_wipe(out, sizeof(*out));
    return DeviceKeyState::kUnusable;
}

bool ClearPairing() {
    // As the reference's config_unpair(): the endpoints first, the credentials, and
    // the setup marker last, once the rest is verifiably gone.
    static const char* const kKeys[] = {
        "api_url", "api_url_v2", "noise_host", "access_token", "refresh_token", kTokenExpiresKey,
        "username", "setup_vm", "node_id", "dev_key", "dev_key_id", "bound_vm_id", "bound_vm_kind",
    };
    bool ok = true;
    for (const char* key : kKeys) {
        ok = WriteString(key, nullptr) && ok;
    }
    for (const char* key : kKeys) {
        ok = KeyAbsent(key) && ok;
    }
    if (ok) ok = WriteString(kSetupCompleteKey, nullptr) && KeyAbsent(kSetupCompleteKey);
    ESP_LOGI(TAG, "pairing %s (SDK token kept)", ok ? "erased" : "NOT fully erased");
    return ok;
}

}  // namespace pet::muse

extern "C" bool muse_store_setup_complete(void) { return pet::muse::SetupComplete(); }
