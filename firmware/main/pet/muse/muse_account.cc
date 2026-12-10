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
 * Modified for DeskBot: esp32/main/app.c's device token upkeep (ensure_access_token_ready, fetch_vms_with_refresh), VM binding and choice (load_vm_binding, load_muse_device_auth) and app_hatch_vm_credentials / hatch_vm_task ported to C++ onto muse_store; no legacy-token migration or minting.
 */
// Muse account API (see muse_account.h). Ported from the Muse gadget SDK's
// esp32/main/app.c (Apache-2.0, components/MUSE_NOTICE.md) over its vm_api.c and
// vm_connect.h. The rules are the reference's: the stored access token is used until
// something refuses it (or its expiry has passed), a refresh goes straight to the
// refresh-token leg, a 401 on a refresh that may not keep the stale token unpairs, a
// 403 backs off, and a 401 from using a freshly refreshed token is not a revocation.
// Tokens never reach the log.
#include "muse_account.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sys/time.h>

#include <atomic>
#include <cstring>

#include "sdkconfig.h"

extern "C" {
#include "device_key.h"
#include "muse_server_hosts.h"
#include "vm_api.h"
#include "vm_connect.h"
}
#include "muse_compat.h"
#include "muse_control.h"
#include "muse_glue.h"
#include "muse_provision.h"
#include "muse_store.h"

#define TAG "MuseAccount"

namespace pet::muse::account {
namespace {

// noise_control.cpp's default; muse_server_hosts.h allows only it.
constexpr const char* kNoiseDefaultHost = "hatch.metaaivm.com";
// Internal-RAM helper task (hatch_vm_task's size: TLS buffers are in PSRAM here).
constexpr uint32_t kTaskStack = 8192;
// A refused (403) refresh: wait before asking again, doubling (app.c's VM auth backoff).
constexpr int64_t kRefusalMinUs = 60LL * 1000000;
constexpr int64_t kRefusalMaxUs = 30LL * 60 * 1000000;
// 2024-01-01: an earlier wall clock was never set.
constexpr int64_t kWallClockSetAfter = 1704067200LL;

std::atomic<bool> g_revoked{false};
// Under the setup gate.
int64_t g_refused_until_us = 0;
int64_t g_refusal_backoff_us = kRefusalMinUs;

void Wipe(std::string& s) {
    device_key_wipe(s.data(), s.size());
    s.clear();
}

// Runs fn on a fresh task with an internal-RAM stack and waits for it: NVS (and
// so flash) is read and written there, never on the caller's stack, which may be
// in PSRAM (the chat session's).
template <typename F>
bool RunOnHelperTask(const char* name, F&& fn) {
    struct Ctx {
        F* fn;
        TaskHandle_t waiter;
    } ctx{&fn, xTaskGetCurrentTaskHandle()};
    auto entry = [](void* arg) {
        auto* c = static_cast<Ctx*>(arg);
        (*c->fn)();
        xTaskNotifyGive(c->waiter);  // ctx is the caller's: not touched after this
        helper_task_delete(nullptr);
    };
    if (helper_task_create(entry, name, kTaskStack, &ctx, 4, nullptr) != pdPASS) {
        ESP_LOGW(TAG, "%s: no memory for its task", name);
        return false;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    return true;
}

// identity_node_id(): the id stored at setup, else this boot's setup id.
std::string DeviceNodeId() {
    std::string node = NodeId();
    return node.empty() ? std::string(provision::SetupNodeId()) : node;
}

// endpoints_from_store() (API half) and the SDK token refresh carries.
void LoadEndpoints() {
    std::string url = ApiUrlV2();
    vm_api_set_base_url(url.empty() ? nullptr : url.c_str());  // falls back to the default unless allowed
    std::string sdk = SdkToken();
    vm_api_set_sdk_token(sdk.empty() ? nullptr : sdk.c_str());
    Wipe(sdk);
}

// access_expires_from(): now + expires_in while the wall clock is set, else the
// response's Date + expires_in, else 0 (none).
uint64_t AccessExpiresFrom(int64_t expires_in_s, int64_t server_date_s) {
    if (expires_in_s <= 0) return 0;
    struct timeval tv;
    if (gettimeofday(&tv, nullptr) == 0 && static_cast<int64_t>(tv.tv_sec) >= kWallClockSetAfter) {
        return static_cast<uint64_t>(tv.tv_sec) + static_cast<uint64_t>(expires_in_s);
    }
    if (server_date_s >= kWallClockSetAfter) {
        return static_cast<uint64_t>(server_date_s) + static_cast<uint64_t>(expires_in_s);
    }
    return 0;
}

// The stored access token's access_expires_at has passed (false when either it or
// the wall clock is unknown).
bool AccessTokenExpired() {
    uint64_t exp = TokenExpiresAt();
    struct timeval tv;
    if (!exp || gettimeofday(&tv, nullptr) != 0 || static_cast<int64_t>(tv.tv_sec) < kWallClockSetAfter) {
        return false;
    }
    return static_cast<uint64_t>(tv.tv_sec) >= exp;
}

bool RefusalBackoffActive() { return g_refused_until_us && esp_timer_get_time() < g_refused_until_us; }

void NoteCredentialsAccepted() {
    g_refused_until_us = 0;
    g_refusal_backoff_us = kRefusalMinUs;
}

// note_device_token_refused_unlocked(): a 403 doesn't prove the credential dead.
void NoteCredentialsRefused(const char* context) {
    ESP_LOGW(TAG, "%s: device credentials refused; keeping them, retrying in %lld s", context,
             static_cast<long long>(g_refusal_backoff_us / 1000000));
    g_refused_until_us = esp_timer_get_time() + g_refusal_backoff_us;
    g_refusal_backoff_us = g_refusal_backoff_us * 2 > kRefusalMaxUs ? kRefusalMaxUs : g_refusal_backoff_us * 2;
}

// handle_device_token_revoked_unlocked(): the token service refused a refresh with a
// 401, so the credential will never work again. Erase the pairing (Wi-Fi and the SDK
// token kept) so the app can pair again; retrying would only loop.
void HandleRevokedGateHeld(const char* context) {
    ESP_LOGW(TAG, "%s: device credentials revoked; unpairing (Wi-Fi kept)", context);
    NoteCredentialsAccepted();
    if (!provision::ResetSetupGateHeld(context)) {
        ESP_LOGE(TAG, "%s: pairing credential deletion could not be verified", context);
    }
    g_revoked = true;
    ChatPairingChanged();  // the session forgets its VM and stops connecting
    LinkPairingChanged();  // so does the Link control session
}

// ensure_access_token_ready_with_gate_held(): leave a usable access token in NVS,
// refreshing it if it was refused (access_token_rejected) or its expiry passed.
// allow_stale: a refused refresh keeps the old token (true) instead of failing
// (false: a 401 unpairs, a 403 backs off).
bool EnsureAccessTokenReady(bool access_token_rejected, bool allow_stale) {
    std::string access = AccessToken();
    if (access.empty()) {
        ESP_LOGW(TAG, "no device token stored");
        return false;
    }
    Wipe(access);
    std::string refresh = RefreshToken();
    if (refresh.empty()) {
        // The reference mints a pair here; DeskBot's setup always stores one.
        ESP_LOGW(TAG, "device token has no refresh token; using it as it is");
        return !access_token_rejected;
    }
    bool expired = !access_token_rejected && AccessTokenExpired();
    if (!access_token_rejected && !expired) {
        Wipe(refresh);
        return true;  // nothing has complained about this token
    }
    if (RefusalBackoffActive()) {
        // Refused moments ago: wait out the backoff rather than hammer the endpoint.
        Wipe(refresh);
        return !access_token_rejected;
    }
    if (expired) ESP_LOGI(TAG, "device access token past its expiry; refreshing");

    std::string node = DeviceNodeId();
    vm_device_tokens_t tokens = {};
    vm_token_refresh_method_t method = VM_TOKEN_REFRESH_NONE;
    // NULL access token: straight to the refresh-token leg (see vm_api.h; presenting
    // the refused token again can mint a pair that is dead on arrival).
    int rc = vm_api_refresh_device_token(nullptr, refresh.c_str(), node.c_str(), &tokens, &method);
    Wipe(refresh);
    if (rc == 0) {
        bool ok = StoreTokenPair(tokens.access_token, tokens.refresh_token,
                                 AccessExpiresFrom(tokens.expires_in_s, tokens.server_date_s));
        if (ok) NoteCredentialsAccepted();
        ESP_LOGI(TAG, "device token refresh %s (method=%d)", ok ? "stored" : "not stored", static_cast<int>(method));
        if (tokens.access_token) device_key_wipe(tokens.access_token, strlen(tokens.access_token));
        if (tokens.refresh_token) device_key_wipe(tokens.refresh_token, strlen(tokens.refresh_token));
        vm_device_tokens_free(&tokens);
        return ok;
    }
    vm_device_tokens_free(&tokens);
    if (rc == VM_API_ERR_AUTH || rc == VM_API_ERR_REVOKED) {
        if (allow_stale) {
            ESP_LOGW(TAG, "device token refresh rejected; keeping stale token");
            return true;
        }
        if (rc == VM_API_ERR_REVOKED) {
            HandleRevokedGateHeld("device token refresh");
        } else {
            NoteCredentialsRefused("device token refresh");
        }
        return false;
    }
    ESP_LOGW(TAG, "device token refresh failed");
    return allow_stale;
}

// fetch_vms_with_refresh_with_gate_held().
int FetchVmsWithRefresh(vm_info_t* vms, int max) {
    if (!EnsureAccessTokenReady(false, true)) return VM_API_ERR_FAILED;
    std::string access = AccessToken();
    if (access.empty()) return VM_API_ERR_FAILED;
    int count = vm_api_fetch_vms(access.c_str(), vms, max);
    Wipe(access);
    if (count >= 0) NoteCredentialsAccepted();
    if (count != VM_API_ERR_AUTH) return count;

    ESP_LOGW(TAG, "VM fetch rejected token; forcing refresh");
    if (!EnsureAccessTokenReady(true, false)) return VM_API_ERR_AUTH;
    access = AccessToken();
    if (access.empty()) return VM_API_ERR_FAILED;
    count = vm_api_fetch_vms(access.c_str(), vms, max);
    Wipe(access);
    if (count == VM_API_ERR_AUTH) {
        // Not a revocation: only a refresh refused with a 401 proves that. The API can
        // hand back a token every endpoint then rejects; keep the pairing and retry later.
        ESP_LOGW(TAG, "VM fetch still rejected after refresh; leaving pairing intact and retrying later");
        NoteCredentialsRefused("VM fetch");
    } else if (count >= 0) {
        NoteCredentialsAccepted();
    }
    return count;
}

// load_vm_binding() + load_muse_device_auth(): a keyed device authenticates with its
// key, only on the VM it is bound to. This build has no attestation verifier
// (noise_ctrl_attestation_supported() is false), so a key bound to a VM that must
// attest is unusable: connect nowhere rather than fall back to the keyless handshake.
DeviceKeyState LoadAuth(muse_device_auth_t* auth, char* bound_vm_id, size_t cap, std::string* kind_name) {
    *auth = muse_device_auth_t{};
    auth->mode = MUSE_DEVICE_AUTH_KEYLESS;
    bound_vm_id[0] = '\0';
    device_key_binding_t binding;
#if CONFIG_HOMEHUB_DEVICE_KEY_AUTH
    DeviceKeyState state = LoadDeviceKeyBinding(&binding);
#else
    // device_key_state(): a build without device-key auth never uses a key, even one
    // an earlier build stored. DeskBot's pairing doesn't offer one (ble_server.c).
    device_key_wipe(&binding, sizeof(binding));
    DeviceKeyState state = DeviceKeyState::kAbsent;
#endif
    if (state == DeviceKeyState::kPresent && binding.vm_kind == DEVICE_VM_KIND_STANDARD) {
        static_assert(sizeof(auth->key) == DEVICE_KEY_BYTES && sizeof(auth->key_id) == DEVICE_KEY_ID_BYTES);
        memcpy(auth->key, binding.key, sizeof(auth->key));
        memcpy(auth->key_id, binding.key_id, sizeof(auth->key_id));
        auth->mode = MUSE_DEVICE_AUTH_KEYED;
        auth->attested = false;
        snprintf(bound_vm_id, cap, "%s", binding.vm_id);
        if (kind_name) *kind_name = "standard";
    } else if (state != DeviceKeyState::kAbsent) {
        auth->mode = MUSE_DEVICE_AUTH_UNUSABLE;
        if (kind_name) *kind_name = state == DeviceKeyState::kPresent ? "attested (unsupported)" : "unusable";
        state = DeviceKeyState::kUnusable;
    } else if (kind_name) {
        *kind_name = "none";
    }
    device_key_wipe(&binding, sizeof(binding));
    return state;
}

const vm_info_t* FindVmById(const vm_info_t* vms, int count, const char* want) {
    for (int i = 0; i < count; i++) {
        if (vm_entry_has_id(&vms[i], want)) return &vms[i];
    }
    return nullptr;
}

// hatch_vm_task()'s choice: the bound VM only (and only if it is the one asked for)
// on a keyed device; else want_vm, else vm_select_unbound() (no device.set_vm here,
// so the setup VM, the default, then the first).
const vm_info_t* ChooseTarget(const vm_info_t* vms, int count, DeviceKeyState state, const char* bound_vm_id,
                              const char* want_vm) {
    if (state == DeviceKeyState::kPresent) {
        const vm_info_t* target = vm_find_bound(vms, count, bound_vm_id);
        if (target && want_vm && want_vm[0] && !vm_entry_has_id(target, want_vm)) target = nullptr;
        return target;
    }
    const vm_info_t* target = want_vm && want_vm[0] ? FindVmById(vms, count, want_vm) : nullptr;
    if (!target) {
        std::string setup_vm = PreferredVmId();
        target = vm_select_unbound(vms, count, "", setup_vm.c_str());
    }
    return target;
}

// noise_ctrl_get_host(): the stored Noise host if allowed, else the default.
bool NoiseHostInto(char* host, size_t cap) {
    std::string stored = NoiseHost();
    const char* h = !stored.empty() && muse_server_noise_allowed(stored.c_str()) ? stored.c_str() : kNoiseDefaultHost;
    size_t len = strlen(h);
    if (len >= cap) return false;
    memcpy(host, h, len + 1);
    return true;
}

}  // namespace

int ListVms(std::vector<VmSummary>* out, std::string* binding) {
    out->clear();
    int result = VM_API_ERR_FAILED;
    RunOnHelperTask("muse_vms", [&] {
        if (!SetupComplete()) {
            ESP_LOGW(TAG, "not paired with Muse");
            return;
        }
        if (!provision::GateTake(15000, "Muse VM list")) return;
        LoadEndpoints();
        muse_device_auth_t auth;
        char bound_vm_id[DEVICE_KEY_VM_ID_MAX + 1];
        std::string kind;
        DeviceKeyState state = LoadAuth(&auth, bound_vm_id, sizeof(bound_vm_id), &kind);
        device_key_wipe(&auth, sizeof(auth));
        if (binding) *binding = kind;
        vm_info_t vms[VM_API_MAX_VMS] = {};
        int count = FetchVmsWithRefresh(vms, VM_API_MAX_VMS);
        result = count;
        if (count > 0) {
            const vm_info_t* target = state == DeviceKeyState::kUnusable
                                          ? nullptr
                                          : ChooseTarget(vms, count, state, bound_vm_id, "");
            std::string setup_vm = PreferredVmId();
            for (int i = 0; i < count; i++) {
                VmSummary s;
                char derived[128] = "";
                s.id = vms[i].vm_id && vms[i].vm_id[0] ? vms[i].vm_id
                       : vm_derive_id(vms[i].vm_url, derived, sizeof(derived)) ? derived
                                                                                 : "";
                s.name = vms[i].vm_name ? vms[i].vm_name : "";
                s.is_default = vms[i].is_default;
                s.setup = !setup_vm.empty() && vm_entry_has_id(&vms[i], setup_vm.c_str());
                s.bound = bound_vm_id[0] && vm_entry_has_id(&vms[i], bound_vm_id);
                s.target = &vms[i] == target;
                out->push_back(std::move(s));
            }
            for (int i = 0; i < count; i++) {
                if (vms[i].vm_auth_token) device_key_wipe(vms[i].vm_auth_token, strlen(vms[i].vm_auth_token));
            }
            vm_list_free(vms, count);
        }
        provision::GateGive();
    });
    return result;
}

bool HatchVmCredentials(const char* want_vm, char* vm_id, size_t id_cap, char* vm_name, size_t name_cap,
                        char** vm_token, char* host, size_t host_cap, muse_device_auth_t* auth) {
    *auth = muse_device_auth_t{};
    auth->mode = MUSE_DEVICE_AUTH_KEYLESS;
    *vm_token = nullptr;
    if (host_cap) host[0] = '\0';
    // No NVS read here: the caller (Muse chat) runs on a PSRAM stack.
    bool ok = false;
    RunOnHelperTask("muse_vm", [&] {
        if (!SetupComplete() || !provision::GateTake(15000, "Muse VM lookup")) return;
        LoadEndpoints();
        char bound_vm_id[DEVICE_KEY_VM_ID_MAX + 1];
        DeviceKeyState state = LoadAuth(auth, bound_vm_id, sizeof(bound_vm_id), nullptr);
        vm_info_t vms[VM_API_MAX_VMS] = {};
        int count = state == DeviceKeyState::kUnusable ? 0 : FetchVmsWithRefresh(vms, VM_API_MAX_VMS);
        if (count > 0) {
            const vm_info_t* target = ChooseTarget(vms, count, state, bound_vm_id, want_vm);
            const char* token = nullptr;
            // The host with the token, under the gate setup holds while it changes it.
            if (target && NoiseHostInto(host, host_cap) && vm_connect_params(target, vm_id, id_cap, &token)) {
                *vm_token = strdup(token);
                snprintf(vm_name, name_cap, "%s", target->vm_name ? target->vm_name : "");
                ok = *vm_token != nullptr;
            } else if (!target) {
                ESP_LOGW(TAG, "%d VMs, none to connect to%s", count,
                         state == DeviceKeyState::kPresent ? " (the bound VM isn't listed)" : "");
            }
            for (int i = 0; i < count; i++) {
                if (vms[i].vm_auth_token) device_key_wipe(vms[i].vm_auth_token, strlen(vms[i].vm_auth_token));
            }
            vm_list_free(vms, count);
        }
        provision::GateGive();
    });
    if (!ok) {
        free(*vm_token);
        *vm_token = nullptr;
    }
    return ok;
}

bool TakePairingRevoked() { return g_revoked.exchange(false); }

}  // namespace pet::muse::account
