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

}  // namespace pet::muse
