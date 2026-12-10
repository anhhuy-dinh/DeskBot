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
 * Modified for DeskBot: esp32/main/voice_muse_chat.c's stand-ins for the Muse settings, state, Wi-Fi and Link hooks, ported to C++ onto muse_store, muse_account and xiaozhi Wi-Fi, with a C++ API for the pet.
 */
// DeskBot's side of the Muse chat session (see muse_glue.h). As the Voice PE's
// main/voice_muse_chat.c: the session always uses the paired account, its Noise host
// and its VM. The session task's stack is in PSRAM, where reading flash would crash,
// so what it asks for comes from RAM copies made here.
#include "muse_glue.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <wifi_manager.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

extern "C" {
#include "chat/muse_chat.h"
#include "chat/muse_chat_priv.h"
#include "chat/muse_link.h"
#include "chat/muse_settings.h"
#include "chat/muse_state.h"
#include "chat/muse_wifi.h"
#include "muse_server_hosts.h"
}
#include "muse_account.h"
#include "muse_provision.h"
#include "muse_store.h"
#include "muse_voice.h"

#define TAG "MuseChat"

namespace pet::muse {
namespace {

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
std::atomic<bool> g_linked{false};
std::atomic<bool> g_started{false};
char g_host[MUSE_HOST_MAX + 1];
char g_node[MUSE_CHAT_NODE_MAX + 1];

std::atomic<int> g_presence{MUSE_PRESENCE_UNKNOWN};
std::atomic<uint32_t> g_presence_version{0};
char g_presence_text[MUSE_PRESENCE_TEXT_MAX];  // under g_lock

std::mutex g_cb_mutex;
ReplyCallback g_cb;

// voice_hatch_refresh(): the pairing state, Noise host and node id, into RAM.
void RefreshFromStore() {
    std::string host = NoiseHost();
    if (!muse_server_noise_allowed(host.c_str())) host.clear();
    std::string node = NodeId();
    if (node.empty()) node = provision::SetupNodeId();  // identity_node_id()
    bool linked = SetupComplete();
    portENTER_CRITICAL(&g_lock);
    strlcpy(g_host, host.c_str(), sizeof(g_host));
    strlcpy(g_node, node.c_str(), sizeof(g_node));
    portEXIT_CRITICAL(&g_lock);
    g_linked = linked;
}

void Deliver(ReplyEvent event, const char* text) {
    std::lock_guard<std::mutex> g(g_cb_mutex);
    if (g_cb) g_cb(event, text);
}

}  // namespace

void StartChat() {
    static std::mutex start_mutex;  // the pet task and the console may both start it
    std::lock_guard<std::mutex> g(start_mutex);
    RefreshFromStore();
    if (g_started) {
        muse_hatch_config_changed();
        return;
    }
    // Only a running session counts as started: before that its queues and turn state
    // may not exist, and the voice calls would hit NULL handles.
    // A failed start frees what it made, so the next call tries again (a talk turn retries).
    muse_hatch_start();
    if (!muse_hatch_running()) {
        static unsigned failures = 0;  // under start_mutex
        ++failures;
        if ((failures & (failures - 1)) == 0) {  // 1st, 2nd, 4th, 8th...: no log flood
            ESP_LOGE(TAG, "chat session failed to start (%u tries)", failures);
        }
        return;
    }
    g_started = true;
    ESP_LOGI(TAG, "chat session started (%s)", g_linked ? "paired" : "not paired");
}

void ChatPairingChanged() {
    RefreshFromStore();
    if (g_started) muse_hatch_config_changed();
}

bool ChatStarted() { return g_started; }

bool ChatReady() { return g_started && muse_hatch_ready(); }

std::string ChatStatusLine() {
    if (!g_started) return "chat not started";
    muse_hatch_status_t st;
    muse_hatch_status(&st);
    std::string line = muse_hatch_state_name(st.state);
    if (st.detail[0]) {
        line += " (";
        line += st.detail;
        line += ")";
    }
    if (st.vm_id[0]) {
        line += ", vm ";
        line += st.vm_id;
    }
    static const char* const kPresence[] = {"unknown", "idle", "busy", "needs approval", "out of credits"};
    int p = g_presence.load();
    line += ", muse ";
    line += p >= 0 && p < 5 ? kPresence[p] : "?";
    std::string text = PresenceText();
    if (!text.empty()) line += " \"" + text + "\"";
    return line;
}

void SetReplyCallback(ReplyCallback cb) {
    std::lock_guard<std::mutex> g(g_cb_mutex);
    g_cb = std::move(cb);
}

bool SendText(const std::string& text) {
    if (!g_started || text.empty()) return false;
    char* copy = strdup(text.c_str());
    if (!copy) return false;
    muse_hatch_text_turn(copy);  // takes it
    return true;
}

void CancelText() {
    if (g_started) muse_hatch_text_cancel();
}

bool VoiceBegin() {
    if (!g_started) return false;
    muse_hatch_turn_begin();
    return true;
}

void VoiceAudio(const int16_t* pcm, size_t frames) {
    if (g_started) muse_hatch_turn_audio(pcm, frames);
}

void VoiceEnd() {
    if (g_started) muse_hatch_turn_end();
}

void VoiceCancel() {
    if (g_started) muse_hatch_turn_cancel();
}

VoiceEv VoiceEvent(char* text, size_t cap) {
    if (!g_started) return VoiceEv::kNone;
    switch (muse_hatch_turn_event(text, cap)) {
        case MUSE_HATCH_EV_HEARD: return VoiceEv::kHeard;
        case MUSE_HATCH_EV_REPLY: return VoiceEv::kReply;
        case MUSE_HATCH_EV_DONE: return VoiceEv::kDone;
        case MUSE_HATCH_EV_ERROR: return VoiceEv::kError;
        case MUSE_HATCH_EV_SENT: return VoiceEv::kSent;
        default: return VoiceEv::kNone;
    }
}

size_t VoiceRead(int16_t* pcm, size_t frames, int wait_ms) {
    return g_started ? muse_hatch_turn_read(pcm, frames, wait_ms) : 0;
}

bool VoiceCaption(size_t played, char* out, size_t cap) {
    if (cap) out[0] = '\0';
    return g_started && cap && muse_hatch_turn_caption(played, out, cap);
}

int Presence(uint32_t* version) {
    if (version) *version = g_presence_version.load();
    return g_presence.load();
}

std::string PresenceText() {
    char text[MUSE_PRESENCE_TEXT_MAX];
    portENTER_CRITICAL(&g_lock);
    memcpy(text, g_presence_text, sizeof(text));
    portEXIT_CRITICAL(&g_lock);
    text[sizeof(text) - 1] = '\0';
    return text;
}

bool TakePairingRevoked() { return account::TakePairingRevoked(); }

}  // namespace pet::muse

// ---- The hooks the ported session calls (voice_muse_chat.c's stubs) ----

using namespace pet::muse;

extern "C" bool muse_link_hatch_linked(void) { return g_linked.load(); }

// app_hatch_vm_credentials() does its work on a task of its own (muse_account.cc), with
// the device's Noise host and, on a keyed device, its device key.
extern "C" bool muse_link_hatch_vm(const char* want_vm, char* vm_id, size_t id_cap, char* vm_name,
                                   size_t name_cap, char** vm_token, char* host, size_t host_cap,
                                   muse_device_auth_t* auth) {
    *auth = muse_device_auth_t{};
    auth->mode = MUSE_DEVICE_AUTH_KEYLESS;
    if (host_cap) host[0] = '\0';
    return g_linked.load() &&
           account::HatchVmCredentials(want_vm, vm_id, id_cap, vm_name, name_cap, vm_token, host, host_cap, auth);
}

extern "C" bool muse_wifi_connected(void) { return WifiManager::GetInstance().IsConnected(); }

// Only for a Muse token of its own (never here): the stored Noise host.
extern "C" void muse_settings_hatch_host(char out[MUSE_HOST_MAX + 1]) {
    portENTER_CRITICAL(&g_lock);
    strlcpy(out, g_host, MUSE_HOST_MAX + 1);
    portEXIT_CRITICAL(&g_lock);
}

// No VM of its own: the pairing's choice (muse_account.cc).
extern "C" void muse_settings_hatch_vm(char out[MUSE_VM_MAX + 1]) { out[0] = '\0'; }

// No token of its own: the paired account's.
extern "C" void muse_settings_hatch_token(char out[MUSE_TOKEN_MAX + 1]) { out[0] = '\0'; }

extern "C" size_t muse_settings_hatch_token_len(void) { return 0; }

// The session's own TTS path (MP3 from a TTS API) stays off: replies are paced silently
// and DeskBot speaks them itself (muse_chat_reply_message below, muse_voice).
extern "C" bool muse_settings_speaker_on(void) { return false; }

// A voice-turn reply message, whole, as the session starts showing it (session task:
// voice::Speak only copies it and never blocks). Not logged here: MuseTalk logs the reply.
extern "C" void muse_chat_reply_message(const char* text, size_t len) { voice::Speak(text, len); }

// The talk bubble's page (pet_ui ShowTalkText: Montserrat 28 in a ~300 px wide box).
extern "C" void muse_state_page(const char* text, int* cols, int* lines) {
    (void)text;
    *cols = kCaptionCols;
    *lines = kCaptionLines;
}

// Muse's status, for the pet to poll (Presence()); the session task never touches LVGL.
extern "C" void muse_state_set_presence(muse_presence_t presence, const char* text) {
    portENTER_CRITICAL(&g_lock);
    strlcpy(g_presence_text, text ? text : "", sizeof(g_presence_text));
    portEXIT_CRITICAL(&g_lock);
    g_presence = presence;
    g_presence_version.fetch_add(1);
}

// Every chat turn names the paired node. A copy taken under g_lock, so a re-pair
// rewriting g_node never hands the session a torn id. Only the session task calls
// this, so one static copy is enough.
extern "C" const char* muse_chat_node_id(void) {
    static char copy[MUSE_CHAT_NODE_MAX + 1];
    portENTER_CRITICAL(&g_lock);
    strlcpy(copy, g_node, sizeof(copy));
    portEXIT_CRITICAL(&g_lock);
    return copy;
}

// Each typed-turn event, to the pet's callback (session task).
extern "C" void muse_chat_console_event(const char* type, const char* text) {
    static const struct {
        const char* type;
        ReplyEvent event;
    } kMap[] = {
        {"sent", ReplyEvent::kSent},
        {"busy", ReplyEvent::kBusy},
        {"text", ReplyEvent::kText},
        {"final", ReplyEvent::kFinal},
        {"message_done", ReplyEvent::kMessageDone},
        {"done", ReplyEvent::kDone},
        {"error", ReplyEvent::kError},
    };
    for (const auto& m : kMap) {
        if (strcmp(type, m.type) == 0) {
            Deliver(m.event, text);
            return;
        }
    }
}
