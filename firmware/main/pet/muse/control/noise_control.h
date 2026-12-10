/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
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
 * Modified for DeskBot: trimmed to the Wi-Fi control session's registration
 * and keepalive (no command callback, agent name, power save, attestation,
 * BLE device session, active tasks or extra daemon requests); adds
 * noise_ctrl_ping() and noise_ctrl_link_status() for DeskBot's console.
 * Kept declarations are verbatim. See components/MUSE_NOTICE.md.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cJSON cJSON;

typedef uint64_t noise_ctrl_session_generation_t;

static inline noise_ctrl_session_generation_t
noise_ctrl_next_session_generation(noise_ctrl_session_generation_t current) {
    current++;
    return current == 0 ? 1 : current;
}

static inline bool noise_ctrl_session_is_current(
    noise_ctrl_session_generation_t result_generation,
    noise_ctrl_session_generation_t current_generation) {
    return result_generation != 0 && result_generation == current_generation;
}

// 24 hours, in microseconds.
static const uint64_t NOISE_CTRL_HEARTBEAT_INTERVAL_US = 86400000000ULL;

// Traffic does not affect the heartbeat deadline; a new session starts unsent.
static inline bool noise_ctrl_heartbeat_due(
    bool registered, bool sent, uint64_t now_us, uint64_t last_sent_us) {
    return registered &&
           (!sent || now_us - last_sent_us >= NOISE_CTRL_HEARTBEAT_INTERVAL_US);
}

typedef void (*noise_ctrl_status_cb)(const char *status);

void noise_ctrl_init(const char *node_id, const char *display_name,
                     noise_ctrl_status_cb on_status);

// Override the Noise host. NULL or empty restores the compiled default.
void noise_ctrl_set_host(const char *host);

// The node id link.register sends from the next registration on (both the
// Wi-Fi session and the one over BLE): a setup that gives the device a new id,
// such as one set up by earlier firmware, changes it without a restart.
void noise_ctrl_set_node_id(const char *node_id);

// Copies the host the control session dials (the provisioned noise_host, or
// the default). False when it does not fit `cap`.
bool noise_ctrl_get_host(char *out, size_t cap);

bool noise_ctrl_connect(const char *vm_id, const char *auth_token,
                        const char *network_ssid);

void noise_ctrl_disconnect(void);

// noise_ctrl_disconnect(), and the session's VM and token are forgotten too:
// noise_ctrl_reconnect() then has nothing to start.
void noise_ctrl_forget(void);

// Starts the last session again, after noise_ctrl_disconnect(): the same VM
// and token, with network_ssid as in noise_ctrl_connect(). False if there was
// none, or it was forgotten, or it couldn't start.
bool noise_ctrl_reconnect(const char *network_ssid);

bool noise_ctrl_is_connected(void);

// From noise_ctrl_connect() until noise_ctrl_disconnect(), connected or not:
// the session reconnects by itself meanwhile.
bool noise_ctrl_is_running(void);

// Builds the device.health payload object; the caller owns it. Also embedded in
// bug.report so a filed bug carries the connectivity history. The bug.report
// copy holds the full history but leaves out the SSID, like the rest of the
// report's explicit fields; device.health holds only the recent events.
cJSON *noise_ctrl_device_health_json(bool for_bug_report);

// ---- DeskBot additions (console) ----

// session.ping on the Wi-Fi session: one link.heartbeat on the open,
// registered session, as noise_ctrl_ble_ping() does over BLE. Doesn't block:
// the session task sends it. False when there is no registered session.
bool noise_ctrl_ping(void);

// What `muse link` prints. No token, no payload. Times are
// esp_timer_get_time() microseconds, 0 for never.
typedef struct {
    bool running;            // noise_ctrl_is_running()
    bool connected;          // the WebSocket and Noise session are up
    bool registered;         // link.register acknowledged on this session
    bool register_rejected;  // the VM answered link.register with an error
    uint32_t sessions;       // sessions that came up since boot
    uint32_t failed_attempts;  // failed attempts since the last session came up
    int64_t up_since_us;     // this session came up
    int64_t last_ws_ping_us; // the last WebSocket keepalive ping went
    int64_t last_rx_us;      // the last frame (or pong) came in
    int64_t last_heartbeat_us;  // the last link.heartbeat went
    char vm_id[40];          // the session's VM (cut short)
    char last_end[48];       // why the last session (or attempt) ended
} noise_ctrl_link_status_t;

void noise_ctrl_link_status(noise_ctrl_link_status_t *out);

#ifdef __cplusplus
}
#endif
