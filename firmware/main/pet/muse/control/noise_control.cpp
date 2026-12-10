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
 * Modified for DeskBot: esp32/main/noise_control.cpp trimmed to the Wi-Fi
 * control session's registration and keepalive: TLS, WebSocket upgrade,
 * keyless Noise handshake, POST /api/gadget/control, link.register,
 * link.heartbeat, WebSocket keepalive pings, the replies a registered device
 * owes (device.health, device.guide, "unsupported" for anything else) and
 * reconnect with backoff. Left out: the tunnel, extra daemon requests, the
 * agent-name fetch, the device-key handshake (DeskBot is built without
 * CONFIG_HOMEHUB_DEVICE_KEY_AUTH), the BLE device session, error reports,
 * connectivity history, the watchdog, power save, TLS session resumption and
 * the board-specific commands. The session task's stack is in PSRAM and runs
 * on core 1 at priority 3 (as DeskBot's chat session: core 0 at 5 starved
 * the main loop). Buffers are sized for control traffic and taken from PSRAM.
 * Adds noise_ctrl_ping() and noise_ctrl_link_status(). See
 * components/MUSE_NOTICE.md.
 */

#include "noise_control.h"
#include "noise_upgrade.h"
#include "ws_mask.h"

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <atomic>

#include "esp_log.h"
// DeskBot: the board's ids for register_family.h (no board overlays here).
// The hardware is the SDK's waveshare-s3-175 board.
#define CONFIG_MUSE_DEVICE_MODEL_ID "muse-gadget-waveshare-s3-175"
#define CONFIG_MUSE_DEVICE_MODEL_NAME "DeskBot (Waveshare ESP32-S3-Touch-AMOLED-1.75)"
#include "register_family.h"   // after sdkconfig.h, which esp_log.h brings
#include "esp_timer.h"
#include "esp_tls.h"
#include "network_proxy_tls.h"
#include "esp_crt_bundle.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_app_desc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"

extern "C" {
#include "cJSON.h"
#include "device_key.h"          // device_key_wipe()
#include "muse_server_hosts.h"
}

#include "noise_device_key_auth.h"   // the WebSocket close-frame helpers

#include <xplat/noise/core/ClientSession.h>
#include <xplat/noise/core/InitiatorHandshake.h>
#include <xplat/noise/core/PsaCryptoBackend.h>
#include <xplat/noise/core/ServiceCodec.h>

using namespace musegadgets::noise::core;

static const char *TAG = "link.noise_ctrl";

#define NOISE_DEFAULT_HOST "hatch.metaaivm.com"
static char s_noise_host[256] = NOISE_DEFAULT_HOST;
#define NOISE_PATH       "/v1/noise"
#define NOISE_PORT       443
#define CTRL_STREAM_ID   1

#define RECONNECT_MIN_MS          1000
#define RECONNECT_MAX_MS          15000
#define RECONNECT_AUTH_FAILED_MS  60000
#define RECONNECT_DELAY_STEP_MS   250
#define KEEPALIVE_INTERVAL_MS     60000
// A half-open TCP connection (the WAN drops, then comes back with the NAT
// mapping gone) keeps accepting our writes, so a send failure can take lwIP's
// whole retransmit budget (15+ minutes) to surface. Only inbound traffic proves
// the VM can still reach us: give up after two unanswered keepalive pings.
#define RX_IDLE_TIMEOUT_MS        150000
#define IDLE_QUIET_MS             50      // quiet this long,
#define IDLE_POLL_MS              10      // then wait on the socket at most this long
#define STABLE_SESSION_MS         30000
#define VM_REFRESH_FAILURES       3

// DeskBot: the buffers of the reference's build without extra daemon
// requests (SVC_FRAME_SCRATCH 12 KB; outbound scratch and BodyChunks as a
// board without SMALL_CONTROL_SESSION), all in PSRAM. Only control JSON
// crosses this session, so the WebSocket buffers take the size the reference
// gives a PSRAM-less board (16 KB), not the protocol's largest frame.
#define SVC_FRAME_SCRATCH (12 * 1024)
#define OUT_SVC_SCRATCH   12288
#define OUT_ENV_SCRATCH   12288
// Max BodyChunk payload for a single control-stream ServiceFrame. Kept well
// under the outbound scratch above so the ServiceFrame/envelope always fit;
// larger control messages are split across multiple BodyChunks. The daemon
// reassembles by the u32-LE length prefix, so chunk boundaries are transparent.
#define CTRL_BODY_CHUNK_MAX 8192
// Free bytes kept in front of the outbound WebSocket payload in ws_buf, so the
// frame header (at most 14 bytes) can go in front of it and the frame leave in
// one TLS write. 32 also keeps the payload, which Noise seals in place,
// aligned to a cache line for the AES DMA.
#define WS_HEADROOM 32
#define WS_BUF_SIZE (16 * 1024)
#define WS_RX_BUF_SIZE WS_BUF_SIZE

// DeskBot: the session task (the reference's NOISE_CTRL_STACK), in PSRAM.
#define NOISE_CTRL_STACK 12288
#define NOISE_CTRL_PRIORITY 3
#define NOISE_CTRL_CORE 1

// From noise_tunnel_internal.h / noise_tunnel.cpp (not ported): TOTAL free
// DMA is the burst margin: roughly two 8 KiB batches (or ten MTU-sized
// buffers) for the chunk plus concurrent WiFi/lwIP churn. Keep this at the
// result-queue boundary and before every control chunk. It is not a
// contiguous-allocation requirement or a reservation.
#define NOISE_TX_DMA_RESERVE_BYTES (16 * 1024)
// The AES-GCM DMA descriptors and context of one seal (see noise_tunnel.cpp).
static constexpr size_t NOISE_TX_DMA_CONTIGUOUS_BYTES = 2 * 1024;

static bool noise_tx_has_dma_headroom(size_t *dma_free) {
    size_t available = heap_caps_get_free_size(MALLOC_CAP_DMA);
    if (dma_free) *dma_free = available;
    return available >= NOISE_TX_DMA_RESERVE_BYTES;
}

static bool noise_tx_has_contiguous_dma_headroom(void) {
    return heap_caps_get_largest_free_block(MALLOC_CAP_DMA)
        >= NOISE_TX_DMA_CONTIGUOUS_BYTES;
}

static char s_node_id[64];
static char s_display_name[64];
static char s_wifi_ssid[33];
static noise_ctrl_status_cb s_status_cb = nullptr;

static char s_vm_id[128];
static char *s_auth_token = nullptr;
static volatile bool s_connected = false;
static std::atomic<bool> s_running{false};
// link.register request id for the current session, and whether its reply has
// arrived. Session-task-owned: written before the event loop, read/reset
// within it.
static char s_register_req_id[40] = {0};
static bool s_register_acked = false;
static bool s_heartbeat_registered = false;
// The VM answered link.register with an error: not registered (no invokes), but no longer
// waiting either. A new session registers again.
static bool s_register_rejected = false;
static TaskHandle_t s_task = nullptr;

static SemaphoreHandle_t s_connect_mutex = nullptr;
// Only the single Noise session task advances this nonzero generation.
static noise_ctrl_session_generation_t s_session_generation_counter = 0;

// The session is owned by the session task; outbound calls from other tasks
// go through a queue.
struct pending_result {
    noise_ctrl_session_generation_t session_generation;
    char *request_id;
    cJSON *result;
    int64_t queued_us;   // when it was queued
};
static QueueHandle_t s_result_q = nullptr;

// DeskBot: noise_ctrl_ping() asked for a link.heartbeat now.
static std::atomic<bool> s_ping_asked{false};

// DeskBot: what noise_ctrl_link_status() reports. Written by the session
// task, copied under s_stat_lock.
static portMUX_TYPE s_stat_lock = portMUX_INITIALIZER_UNLOCKED;
static noise_ctrl_link_status_t s_stat;

static void stat_set_end(const char *reason) {
    portENTER_CRITICAL(&s_stat_lock);
    strlcpy(s_stat.last_end, reason ? reason : "", sizeof(s_stat.last_end));
    portEXIT_CRITICAL(&s_stat_lock);
}

// ---- helpers ----------------------------------------------------------------

static void notify_status(const char *s) {
    if (s_status_cb) s_status_cb(s);
}

static void copy_wifi_ssid(char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    size_t len = strnlen(s_wifi_ssid, out_len - 1);
    memcpy(out, s_wifi_ssid, len);
    out[len] = '\0';
}

static void store_wifi_ssid(const char *ssid) {
    if (!ssid || !*ssid) {
        s_wifi_ssid[0] = '\0';
        return;
    }
    size_t len = strnlen(ssid, sizeof(s_wifi_ssid) - 1);
    memcpy(s_wifi_ssid, ssid, len);
    s_wifi_ssid[len] = '\0';
}

static constexpr int64_t WS_FRAME_TIMEOUT_US = 15000000;
// Status code of the last WebSocket close frame (0: none). Session task only.
static uint16_t s_last_close_code = 0;

// A TLS read or write that would block (the session's socket is non-blocking
// once it's up): wait a tick and try again. Every loop that calls this is
// bounded by its own deadline (WS_FRAME_TIMEOUT_US, 15 s) and gives up after
// it. (DeskBot has no Link session watchdog to feed here: muse_wdt.h.)
static void io_retry_wait(void) {
    vTaskDelay(1);
}

static ssize_t write_all(esp_tls_t *tls, const void *buf, size_t len) {
    const uint8_t *p = static_cast<const uint8_t *>(buf);
    size_t off = 0;
    int64_t deadline = esp_timer_get_time() + WS_FRAME_TIMEOUT_US;
    while (off < len) {
        if (!s_running || esp_timer_get_time() >= deadline) return -1;
        ssize_t n = esp_tls_conn_write(tls, p + off, len - off);
        if (n > 0) {
            off += static_cast<size_t>(n);
        } else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) {
            io_retry_wait();
        } else {
            return n;
        }
    }
    return static_cast<ssize_t>(off);
}

static void make_uuid(char *out, size_t n) {
    uint32_t a = esp_random(), b = esp_random(), c = esp_random(), d = esp_random();
    snprintf(out, n, "%08lx-%04lx-%04lx-%04lx-%04lx%08lx",
             (unsigned long)a,
             (unsigned long)(b & 0xffff),
             (unsigned long)((b >> 16) & 0x0fff) | 0x4000UL,
             (unsigned long)((c & 0x3fffUL) | 0x8000UL),
             (unsigned long)((c >> 16) & 0xffffUL),
             (unsigned long)d);
}

// ---- WebSocket framing (binary frames only) ---------------------------------

// Minimal WS client framer. We only send binary frames (opcode 0x2) with
// masking, and receive binary frames. The server expects a standard
// WS upgrade and then passes raw binary payloads to its ingress proxy.

// Send a masked binary WS frame.
static bool ws_send_binary(esp_tls_t *tls, const uint8_t *payload, size_t len) {
    // Frame header: FIN + opcode 0x2, MASK + payload length, 4-byte mask key.
    uint8_t hdr[14];
    size_t hdr_len = 0;
    hdr[0] = 0x82; // FIN | binary
    if (len < 126) {
        hdr[1] = 0x80 | static_cast<uint8_t>(len);
        hdr_len = 2;
    } else if (len <= 65535) {
        hdr[1] = 0x80 | 126;
        hdr[2] = static_cast<uint8_t>((len >> 8) & 0xff);
        hdr[3] = static_cast<uint8_t>(len & 0xff);
        hdr_len = 4;
    } else {
        hdr[1] = 0x80 | 127;
        for (int i = 0; i < 8; i++) {
            hdr[2 + i] = static_cast<uint8_t>((len >> (56 - 8 * i)) & 0xff);
        }
        hdr_len = 10;
    }

    // Mask key
    uint32_t mask_key = esp_random();
    memcpy(hdr + hdr_len, &mask_key, 4);
    hdr_len += 4;

    // Mask into a stack chunk, the header riding in the first one, so a short
    // frame (the handshake) is one TLS record. Frames from ws_buf take
    // ws_send_frame_inplace() instead.
    const uint8_t *mk = reinterpret_cast<const uint8_t *>(&mask_key);
    uint8_t chunk[512];
    memcpy(chunk, hdr, hdr_len);
    size_t fill = hdr_len;
    size_t off = 0;
    do {
        size_t n = len - off;
        if (n > sizeof(chunk) - fill) n = sizeof(chunk) - fill;
        for (size_t i = 0; i < n; i++) {
            chunk[fill + i] = payload[off + i] ^ mk[(off + i) & 3];
        }
        fill += n;
        if (write_all(tls, chunk, fill) != static_cast<ssize_t>(fill)) {
            return false;
        }
        off += n;
        fill = 0;
    } while (off < len);
    return true;
}

// Send a masked binary WS frame whose payload sits at `payload` with at least
// WS_HEADROOM writable bytes in front of it. The payload is masked in place
// and the header written in front of it, so the frame leaves in ONE TLS write:
// one record (up to CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN) instead of one per
// 512-byte chunk, and one AES-GCM pass. The payload is scratch afterwards.
static bool ws_send_frame_inplace(esp_tls_t *tls, uint8_t *payload, size_t len) {
    uint8_t hdr[14];
    size_t hdr_len;
    hdr[0] = 0x82; // FIN | binary
    if (len < 126) {
        hdr[1] = 0x80 | static_cast<uint8_t>(len);
        hdr_len = 2;
    } else if (len <= 65535) {
        hdr[1] = 0x80 | 126;
        hdr[2] = static_cast<uint8_t>((len >> 8) & 0xff);
        hdr[3] = static_cast<uint8_t>(len & 0xff);
        hdr_len = 4;
    } else {
        hdr[1] = 0x80 | 127;
        for (int i = 0; i < 8; i++) {
            hdr[2 + i] = static_cast<uint8_t>((len >> (56 - 8 * i)) & 0xff);
        }
        hdr_len = 10;
    }
    uint32_t mask_key = esp_random();
    memcpy(hdr + hdr_len, &mask_key, 4);
    hdr_len += 4;

    ws_mask_inplace(payload, len, reinterpret_cast<const uint8_t *>(&mask_key));

    uint8_t *frame = payload - hdr_len;
    memcpy(frame, hdr, hdr_len);
    size_t total = hdr_len + len;
    return write_all(tls, frame, total) == static_cast<ssize_t>(total);
}


// Send a zero-length masked WebSocket ping (opcode 0x9). The peer (the load
// balancer or ingress proxy) replies with a pong, so this generates traffic in BOTH
// directions — unlike the Noise empty-BodyChunk keepalive, which the daemon
// does not answer, leaving the downstream (server→device) path idle and prone
// to middlebox idle-timeout resets.
static bool ws_send_ping(esp_tls_t *tls) {
    // FIN | ping, MASK | len 0, then the 4-byte mask key.
    uint8_t frame[6];
    frame[0] = 0x89;
    frame[1] = 0x80;
    uint32_t mask_key = esp_random();
    memcpy(frame + 2, &mask_key, 4);
    return write_all(tls, frame, sizeof(frame)) == static_cast<ssize_t>(sizeof(frame));
}

// Read a complete WS frame. Returns payload length, -1 on error, 0 on
// connection close, NOISE_DEVICE_KEY_WS_RECV_CLOSED for a close frame (its code in
// s_last_close_code), or NOISE_DEVICE_KEY_WS_RECV_TOO_LARGE when the header announces
// more than `buf_cap` (nothing past the header is read). Handles
// ping/pong frames transparently. Does NOT handle fragmentation (the
// server's ingress proxy controls framing and won't fragment).
// Does NOT handle text frames — all Noise traffic is binary.
static ssize_t ws_recv_frame(esp_tls_t *tls, uint8_t *buf, size_t buf_cap) {
  int64_t deadline = esp_timer_get_time() + WS_FRAME_TIMEOUT_US;
  for (;;) {
    if (!s_running || esp_timer_get_time() >= deadline) return -1;
    // Read 2-byte header
    uint8_t hdr[2];
    size_t have = 0;
    while (have < 2) {
        if (!s_running || esp_timer_get_time() >= deadline) return -1;
        ssize_t n = esp_tls_conn_read(tls, hdr + have, 2 - have);
        if (n > 0) {
            have += static_cast<size_t>(n);
        } else if (n == 0) {
            return 0; // connection closed
        } else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) {
            io_retry_wait();
        } else {
            return -1;
        }
    }

    bool fin = (hdr[0] & 0x80) != 0;
    uint8_t opcode = hdr[0] & 0x0f;
    bool masked = (hdr[1] & 0x80) != 0;
    uint64_t payload_len = hdr[1] & 0x7f;

    if (payload_len == 126) {
        uint8_t ext[2];
        have = 0;
        while (have < 2) {
            if (!s_running || esp_timer_get_time() >= deadline) return -1;
            ssize_t n = esp_tls_conn_read(tls, ext + have, 2 - have);
            if (n > 0) have += static_cast<size_t>(n);
            else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
            else return -1;
        }
        payload_len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
    } else if (payload_len == 127) {
        uint8_t ext[8];
        have = 0;
        while (have < 8) {
            if (!s_running || esp_timer_get_time() >= deadline) return -1;
            ssize_t n = esp_tls_conn_read(tls, ext + have, 8 - have);
            if (n > 0) have += static_cast<size_t>(n);
            else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
            else return -1;
        }
        payload_len = 0;
        for (int i = 0; i < 8; i++) {
            payload_len = (payload_len << 8) | ext[i];
        }
    }

    // Server frames should not be masked, but handle it if so.
    uint8_t mask_key[4] = {0};
    if (masked) {
        have = 0;
        while (have < 4) {
            if (!s_running || esp_timer_get_time() >= deadline) return -1;
            ssize_t n = esp_tls_conn_read(tls, mask_key + have, 4 - have);
            if (n > 0) have += static_cast<size_t>(n);
            else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
            else return -1;
        }
    }

    if (payload_len > buf_cap) {
        ESP_LOGE(TAG, "WS frame too large: %llu > %u",
                 (unsigned long long)payload_len, (unsigned)buf_cap);
        return NOISE_DEVICE_KEY_WS_RECV_TOO_LARGE;
    }
    // RFC 6455 §5.5: control frames carry at most 125 bytes. A longer ping
    // can't be echoed in a pong's 7-bit length field, so fail the connection
    // instead of sending a malformed pong.
    if (opcode >= 0x8 && payload_len > 125) {
        ESP_LOGE(TAG, "WS control frame too large: %llu", (unsigned long long)payload_len);
        return -1;
    }

    // Read payload
    size_t plen = static_cast<size_t>(payload_len);
    have = 0;
    while (have < plen) {
        if (!s_running || esp_timer_get_time() >= deadline) return -1;
        ssize_t n = esp_tls_conn_read(tls, buf + have, plen - have);
        if (n > 0) {
            have += static_cast<size_t>(n);
        } else if (n == 0) {
            return 0;
        } else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) {
            io_retry_wait();
        } else {
            return -1;
        }
    }

    if (masked) {
        for (size_t i = 0; i < plen; i++) {
            buf[i] ^= mask_key[i & 3];
        }
    }

    // Close frame: keep its code; device-key sessions act on it.
    if (opcode == 0x8) {
        s_last_close_code = noise_device_key_ws_close_code(buf, plen);
        ESP_LOGW(TAG, "WS close frame received: code %u", (unsigned)s_last_close_code);
        return NOISE_DEVICE_KEY_WS_RECV_CLOSED;
    }

    // Handle ping → send pong echoing the payload (RFC 6455 §5.5.3)
    if (opcode == 0x9) {
        uint8_t pong_hdr[6];
        pong_hdr[0] = 0x8A; // FIN | pong
        pong_hdr[1] = 0x80 | static_cast<uint8_t>(plen); // masked, len (pings are ≤125)
        uint32_t mask_key = 0;
        memcpy(pong_hdr + 2, &mask_key, 4);
        write_all(tls, pong_hdr, 6);
        if (plen > 0) write_all(tls, buf, plen); // echo payload (unmasked, mask=0)
        continue; // loop to get next real frame
    }

    // Ignore pong
    if (opcode == 0xA) {
        continue;
    }

    (void)fin;
    return static_cast<ssize_t>(plen);
  } // for (;;)
}

// Non-blocking variant: returns -2 when no data is available and -3 for a
// ping or pong.
static ssize_t ws_recv_frame_nonblock(esp_tls_t *tls, uint8_t *buf, size_t cap) {
    int64_t deadline = esp_timer_get_time() + WS_FRAME_TIMEOUT_US;
    if (!s_running) return -1;
    // Read the first header byte (opcode/FIN) non-blocking to check if data
    // is available. This consumes the byte — it's not a true peek.
    uint8_t peek;
    ssize_t n = esp_tls_conn_read(tls, &peek, 1);
    if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) {
        return -2; // no data available
    }
    if (n <= 0) {
        return n == 0 ? 0 : -1;
    }

    // We consumed byte 0 of the WS header (opcode/FIN); now read byte 1
    // (mask/length) to complete the 2-byte header.
    uint8_t hdr1;
    size_t have = 0;
    while (have < 1) {
        if (!s_running || esp_timer_get_time() >= deadline) return -1;
        ssize_t r = esp_tls_conn_read(tls, &hdr1, 1);
        if (r > 0) { have = 1; break; }
        if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) { io_retry_wait(); continue; }
        return -1;
    }

    bool fin = (peek & 0x80) != 0;
    uint8_t opcode = peek & 0x0f;
    bool masked = (hdr1 & 0x80) != 0;
    uint64_t payload_len = hdr1 & 0x7f;

    if (payload_len == 126) {
        uint8_t ext[2]; have = 0;
        while (have < 2) {
            if (!s_running || esp_timer_get_time() >= deadline) return -1;
            ssize_t r = esp_tls_conn_read(tls, ext + have, 2 - have);
            if (r > 0) have += static_cast<size_t>(r);
            else if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
            else return -1;
        }
        payload_len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
    } else if (payload_len == 127) {
        uint8_t ext[8]; have = 0;
        while (have < 8) {
            if (!s_running || esp_timer_get_time() >= deadline) return -1;
            ssize_t r = esp_tls_conn_read(tls, ext + have, 8 - have);
            if (r > 0) have += static_cast<size_t>(r);
            else if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
            else return -1;
        }
        payload_len = 0;
        for (int i = 0; i < 8; i++) payload_len = (payload_len << 8) | ext[i];
    }

    uint8_t mask_key[4] = {0};
    if (masked) {
        have = 0;
        while (have < 4) {
            if (!s_running || esp_timer_get_time() >= deadline) return -1;
            ssize_t r = esp_tls_conn_read(tls, mask_key + have, 4 - have);
            if (r > 0) have += static_cast<size_t>(r);
            else if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
            else return -1;
        }
    }

    if (payload_len > cap) {
        ESP_LOGE(TAG, "WS frame too large: %llu", (unsigned long long)payload_len);
        return -1;
    }
    if (opcode >= 0x8 && payload_len > 125) { // RFC 6455 §5.5, as above
        ESP_LOGE(TAG, "WS control frame too large: %llu", (unsigned long long)payload_len);
        return -1;
    }

    size_t plen = static_cast<size_t>(payload_len);
    have = 0;
    while (have < plen) {
        if (!s_running || esp_timer_get_time() >= deadline) return -1;
        ssize_t r = esp_tls_conn_read(tls, buf + have, plen - have);
        if (r > 0) have += static_cast<size_t>(r);
        else if (r == 0) return 0;
        else if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) io_retry_wait();
        else return -1;
    }

    if (masked) {
        for (size_t i = 0; i < plen; i++) buf[i] ^= mask_key[i & 3];
    }

    if (opcode == 0x8) {
        s_last_close_code = noise_device_key_ws_close_code(buf, plen);
        ESP_LOGW(TAG, "WS close frame received: code %u", (unsigned)s_last_close_code);
        return NOISE_DEVICE_KEY_WS_RECV_CLOSED;
    }
    if (opcode == 0x9) {
        // Echo ping payload in pong (RFC 6455 §5.5.3)
        uint8_t pong_hdr[6];
        pong_hdr[0] = 0x8A;
        pong_hdr[1] = 0x80 | static_cast<uint8_t>(plen);
        memset(pong_hdr + 2, 0, 4); // mask key = 0
        write_all(tls, pong_hdr, 6);
        if (plen > 0) write_all(tls, buf, plen);
        return -3; // control frame: no app data, but the peer is alive
    }
    if (opcode == 0xA) return -3; // pong: reply to our keepalive ping

    (void)fin;
    return static_cast<ssize_t>(plen);
}

// ---- WebSocket upgrade ------------------------------------------------------

// Enough bytes for a status line, and it looks like one. Shares the parser
// with the classification below so the log and the reconnect decision can
// never disagree about whether a status was readable.
static bool upgrade_status_readable(const char *hdr, size_t have) {
    return noise_upgrade_status_code(hdr, have) >= 0;
}

// The two upgrade failure paths. Neither puts response bytes in the log beyond
// the 3-digit status: logs are captured into bug reports now, and the headers
// can carry tokens or edge internals. The status alone still separates "the
// backend said no" from "that wasn't HTTP".
//
// Each message is spelled out in full rather than composed from a shared
// format — tests/test_link_diagnostic_log.py greps this file for the exact
// strings, and a "%s: ..." prefix would hide them from that check.
static void log_upgrade_rejected(const char *hdr, size_t have) {
    if (upgrade_status_readable(hdr, have)) {
        ESP_LOGE(TAG, "upgrade rejected: status %.3s", hdr + 9);
    } else {
        ESP_LOGE(TAG, "upgrade rejected: malformed response");
    }
}

static void log_upgrade_overflow(const char *hdr, size_t have) {
    if (upgrade_status_readable(hdr, have)) {
        ESP_LOGE(TAG, "upgrade response too large: status %.3s", hdr + 9);
    } else {
        ESP_LOGE(TAG, "upgrade response too large: malformed response");
    }
}

static noise_upgrade_result_t ws_upgrade(esp_tls_t *tls) {
    // Request construction lives in noise_upgrade.h so the host tests can run
    // it: escaping vm_id, keeping the bearer in a header and verbatim, and
    // rejecting CR/LF are all decisions worth asserting on real bytes.
    // Auth tokens can be ~1-2 KB, so the buffer is heap, not the 12 KB
    // noise_ctrl task stack.
    size_t req_cap = 512 + NOISE_UPGRADE_ESCAPED_CAP(sizeof(s_vm_id))
                     + (s_auth_token ? strlen(s_auth_token) : 0);
    // DeskBot: PSRAM first, and wiped before it's freed (it holds the bearer).
    char *req = static_cast<char *>(heap_caps_malloc_prefer(
        req_cap, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT));
    if (!req) {
        ESP_LOGE(TAG, "upgrade req malloc failed");
        return NOISE_UPGRADE_FAILED;
    }
    int req_len = noise_upgrade_build_request(
        NOISE_PATH, s_vm_id, s_noise_host,
        s_auth_token ? s_auth_token : "", req, req_cap);

    if (req_len <= 0) {
        ESP_LOGE(TAG, "upgrade request rejected before send");
        device_key_wipe(req, req_cap);
        free(req);
        return NOISE_UPGRADE_FAILED;
    }

    if (write_all(tls, req, req_len) != req_len) {
        ESP_LOGE(TAG, "upgrade write failed");
        device_key_wipe(req, req_cap);
        free(req);
        return NOISE_UPGRADE_FAILED;
    }
    device_key_wipe(req, req_cap);
    free(req);

    // The configured edge attaches an RFC 9209
    // `Proxy-Status` header to error responses — measured at ~1.4 KB on its
    // own, so a bare 401 totals ~1.5 KB. The old 1 KB buffer could not hold
    // even that, which meant every edge-level rejection surfaced as "response
    // too large" and the real status was never readable. Sized for that header
    // with headroom, and heap-allocated for the same reason the request above
    // is: 4 KB has no business on the 12 KB noise_ctrl task stack.
    constexpr size_t kHdrCap = 4096;
    char *hdr = static_cast<char *>(heap_caps_malloc_prefer(   // DeskBot: PSRAM first
        kHdrCap, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT));
    if (!hdr) {
        ESP_LOGE(TAG, "upgrade response malloc failed");
        return NOISE_UPGRADE_FAILED;
    }

    size_t have = 0;
    size_t scanned = 0;  // no header terminator begins before this offset
    noise_upgrade_result_t result = NOISE_UPGRADE_FAILED;
    int64_t deadline = esp_timer_get_time() + WS_FRAME_TIMEOUT_US;
    while (s_running && esp_timer_get_time() < deadline) {
        if (have >= kHdrCap) {
            log_upgrade_overflow(hdr, have);
            result = noise_upgrade_classify(hdr, have, /*overflowed=*/true);
            break;
        }
        ssize_t n = esp_tls_conn_read(tls, hdr + have, kHdrCap - have);
        if (n > 0) {
            have += static_cast<size_t>(n);
            bool terminated = false;
            for (size_t i = scanned; i + 3 < have; i++) {
                if (hdr[i] == '\r' && hdr[i+1] == '\n'
                    && hdr[i+2] == '\r' && hdr[i+3] == '\n') {
                    result = noise_upgrade_classify(hdr, have,
                                                    /*overflowed=*/false);
                    if (result != NOISE_UPGRADE_OK) {
                        log_upgrade_rejected(hdr, have);
                    } else {
                        size_t boundary = i + 4;
                        if (have > boundary) {
                            ESP_LOGW(TAG, "%u leftover bytes after upgrade — discarding",
                                     (unsigned)(have - boundary));
                        }
                    }
                    terminated = true;
                    break;
                }
            }
            if (terminated) break;
            // Re-scan only the tail: a terminator can straddle two reads, so
            // step back 3 bytes rather than rescanning from the start.
            scanned = (have >= 3) ? have - 3 : 0;
        } else if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) {
            io_retry_wait();
        } else {
            ESP_LOGE(TAG, "upgrade read err %d", (int)n);
            break;
        }
    }

    free(hdr);
    return result;
}

// ---- Noise handshake --------------------------------------------------------

static bool noise_handshake(esp_tls_t *tls, ClientSession &session,
                            uint8_t *scratch, size_t scratch_len) {
    // msg1: initiator → responder
    ByteSpan out_span(scratch, scratch_len);
    auto msg1 = session.WriteHandshakeMessage1(out_span);
    if (!msg1.ok()) {
        ESP_LOGE(TAG, "WriteHandshakeMessage1 failed: %s", msg1.status().str());
        return false;
    }
    if (!ws_send_binary(tls, scratch, msg1.size())) {
        ESP_LOGE(TAG, "failed to send handshake msg1");
        return false;
    }
    ESP_LOGI(TAG, "handshake msg1 sent (%u bytes)", (unsigned)msg1.size());

    // msg2: responder → initiator
    ssize_t msg2_len = ws_recv_frame(tls, scratch, scratch_len);
    if (msg2_len <= 0) {
        ESP_LOGE(TAG, "failed to receive handshake msg2: %d", (int)msg2_len);
        return false;
    }
    ESP_LOGI(TAG, "handshake msg2 received (%d bytes)", (int)msg2_len);

    uint8_t peer_extra[256];
    size_t peer_extra_written = 0;
    auto status2 = session.ReadHandshakeMessage2(
        ConstByteSpan(scratch, static_cast<size_t>(msg2_len)),
        ByteSpan(peer_extra, sizeof(peer_extra)),
        peer_extra_written);
    if (!status2.ok()) {
        ESP_LOGE(TAG, "ReadHandshakeMessage2 failed: %s", status2.str());
        return false;
    }

    // msg3: initiator → responder.
    //
    // The payload is the server's protobuf Noise handshake message 3.
    // The server's ingress proxy rejects
    // anything that is not valid protobuf encoding. Sending the bare token
    // string made it drop the session immediately AFTER the crypto handshake
    // completed, so the device saw "session established", sent link.register,
    // and got a close ~60 ms later with nothing logged daemon-side.
    //
    // No field of that message carries a bearer token: its fields hold other
    // credentials and key-exchange data that the server validates separately
    // or refuses outright on the device's handshake path.
    // Our `vm_auth_token` authenticates through the
    // Authorization bearer header on the /v1/noise upgrade above, which is
    // what the server's bearer check reads. The correct owner payload is
    // therefore an EMPTY NoiseHandshakeMessage3 — which encodes to zero bytes,
    // so the device needs no protobuf writer.
    ConstByteSpan auth_payload;
    auto msg3 = session.WriteHandshakeMessage3(auth_payload, out_span);
    if (!msg3.ok()) {
        ESP_LOGE(TAG, "WriteHandshakeMessage3 failed: %s", msg3.status().str());
        return false;
    }
    if (!ws_send_binary(tls, scratch, msg3.size())) {
        ESP_LOGE(TAG, "failed to send handshake msg3");
        return false;
    }
    ESP_LOGI(TAG, "handshake msg3 sent (%u bytes), session established",
             (unsigned)msg3.size());
    return session.isEstablished();
}


static bool flush_outbound(esp_tls_t *tls, ClientSession &session,
                           uint8_t *ws_buf) {
    // The payload goes WS_HEADROOM into ws_buf so its frame header fits in
    // front of it (ws_send_frame_inplace).
    uint8_t *payload = ws_buf + WS_HEADROOM;
    while (session.HasOutboundWebSocketPayload()) {
        ByteSpan ws_span(payload, WS_BUF_SIZE);
        auto sws = session.WriteNextOutboundWebSocketPayload(ws_span);
        if (!sws.ok()) {
            ESP_LOGE(TAG, "WriteNextOutboundWebSocketPayload failed: %s",
                     sws.status().str());
            return false;
        }
        if (!ws_send_frame_inplace(tls, payload, sws.size())) {
            ESP_LOGE(TAG, "ws_send_binary failed");
            return false;
        }
    }
    return true;
}

// The largest control BodyChunk the session's transport takes. The device
// session over BLE (below) may take less: the client's max_message.
static size_t body_chunk_max(const ClientSession &) {
    return CTRL_BODY_CHUNK_MAX;
}

// Owned by the session task. Registration, results and heartbeats share one
// slot, so another u32-LE message never interleaves with a paused message.
struct pending_json_body {
    char *json = nullptr;
    size_t json_len = 0;
    size_t json_offset = 0;  // JSON bytes sent, excluding the length prefix
    bool prefix_sent = false;
    noise_ctrl_session_generation_t session_generation = 0;
    bool is_registration = false;
    bool is_heartbeat = false;
    bool is_error_report = false;
};

static void clear_pending_json_body(pending_json_body &body) {
    free(body.json);
    body = {};
}

static constexpr ServiceType GADGET_SERVICE = ServiceType::Gadget;
#define GADGET_CONTROL_PATH  "/api/gadget/control"

enum class json_send_status { Pending, Complete, Failed };

// Send at most one complete BodyChunk per loop turn, yielding to RX, tunnel
// traffic and WS keepalives between chunks even when DMA headroom stays high.
// Pending preserves ownership and framing state; only an attempted send failure
// is fatal. Never retry that failure: sealing can irrecoverably poison Noise.
// Session is ClientSession, or the device session over BLE (BleSessionOut).
// Whether a session's sends need the TLS path's internal DMA reserve
// (noise_tx_has_dma_headroom(): esp_tls writes from internal DMA memory, so
// Wi-Fi parks a send until 16 KB is free). The device session over BLE
// (BleSessionOut) doesn't: its messages are copied PSRAM first and leave as
// NimBLE notifications, so it never waits for internal RAM. On the
// Watcher's BLE-only build, which idles near 12 KB internal, that wait
// would park link.register forever, silently, right after POST /link-control.
template <typename Session>
struct tx_needs_dma_reserve {
    static constexpr bool value = true;
};

// The service a session's control stream is on: the VM's Gadget API over
// Wi-Fi (POST /api/gadget/control); the device session over BLE
// (BleSessionOut) keeps POST /link-control on the daemon, the route the
// phone's relay carries.
template <typename Session>
struct control_service {
    static constexpr ServiceType value = GADGET_SERVICE;
};

template <typename Session>
static json_send_status send_json_body_chunk(esp_tls_t *tls, Session &session,
                                 pending_json_body &body,
                                 uint8_t *svc_scratch, uint8_t *env_scratch,
                                 uint8_t *ws_buf, bool end_body = false) {
    if (!body.json || body.json_len > UINT32_MAX
        || body.json_offset > body.json_len) return json_send_status::Failed;
    if (body.prefix_sent && body.json_offset == body.json_len) {
        return json_send_status::Complete;
    }
    // Recheck both budgets before EVERY chunk, including retained registration:
    // the queue-boundary sample cannot cover later turns of a paused message.
    if (tx_needs_dma_reserve<Session>::value
        && (!noise_tx_has_dma_headroom(nullptr) || !noise_tx_has_contiguous_dma_headroom())) {
        return json_send_status::Pending;
    }

    size_t prefix_len = body.prefix_sent ? 0 : 4;
    size_t n = body.json_len - body.json_offset;
    size_t chunk_max = body_chunk_max(session);
    if (n > chunk_max - prefix_len) {
        n = chunk_max - prefix_len;
    }
    const uint8_t *data = reinterpret_cast<const uint8_t *>(body.json)
        + body.json_offset;
    if (prefix_len) {
        // Reuse the WS output scratch for just the first chunk. StartOutbound
        // copies the view into svc/env scratch before flush_outbound overwrites
        // ws_buf. Later chunks point directly into the retained JSON buffer.
        static_assert(WS_BUF_SIZE >= CTRL_BODY_CHUNK_MAX,
                      "first chunk must fit WS scratch");
        uint32_t le_len = static_cast<uint32_t>(body.json_len);
        ws_buf[0] = static_cast<uint8_t>(le_len & 0xff);
        ws_buf[1] = static_cast<uint8_t>((le_len >> 8) & 0xff);
        ws_buf[2] = static_cast<uint8_t>((le_len >> 16) & 0xff);
        ws_buf[3] = static_cast<uint8_t>((le_len >> 24) & 0xff);
        memcpy(ws_buf + prefix_len, data, n);
        data = ws_buf;
    }

    bool last = body.json_offset + n == body.json_len;
    BodyChunkView chunk;
    chunk.data = ConstByteSpan(data, prefix_len + n);
    chunk.end_body = last && end_body;
    auto sws = session.StartOutboundBodyChunk(
        control_service<Session>::value, CTRL_STREAM_ID, chunk,
        ByteSpan(svc_scratch, OUT_SVC_SCRATCH),
        ByteSpan(env_scratch, OUT_ENV_SCRATCH));
    if (!sws.ok()) {
        ESP_LOGE(TAG, "StartOutboundBodyChunk failed at JSON byte %u/%u: %s",
                 (unsigned)body.json_offset, (unsigned)body.json_len,
                 sws.status().str());
        return json_send_status::Failed;
    }
    if (!flush_outbound(tls, session, ws_buf)) return json_send_status::Failed;

    body.json_offset += n;
    body.prefix_sent = true;
    return last ? json_send_status::Complete : json_send_status::Pending;
}

// ---- link.register ----------------------------------------------------------

// DeskBot: device.guide's text (the reference's muse_device_guide_md, which
// each board's guide.md fills; DeskBot's own words).
static const char muse_device_guide_md[] =
    "# DeskBot\n\n"
    "DeskBot is a desk pet: a small round AMOLED screen (Waveshare "
    "ESP32-S3-Touch-AMOLED-1.75) with animated eyes, a speaker, microphones, a "
    "motion sensor and a battery.\n\n"
    "- It is linked to Muse over Wi-Fi. This link takes no commands beyond "
    "device.health and device.guide; every other command is unsupported.\n"
    "- Its owner chats with Muse from the device (typed text and voice notes); "
    "replies are shown as text.\n"
    "- It cannot browse, take pictures or control other devices.\n";

static void add_command(cJSON *commands, const char *name,
                        const char *description,
                        cJSON *required, cJSON *optional) {
    cJSON *command = cJSON_CreateObject();
    cJSON_AddStringToObject(command, "description", description);
    cJSON_AddItemToObject(command, "required",
                          required ? required : cJSON_CreateObject());
    cJSON_AddItemToObject(command, "optional",
                          optional ? optional : cJSON_CreateObject());
    cJSON_AddItemToObject(commands, name, command);
}

static void add_register_metadata_string(cJSON **metadata, cJSON *params,
                                         const char *key,
                                         const char *value) {
    if (!value || !value[0]) return;
    // A control character escapes to six JSON bytes (\u00XX), which
    // link.register has no room for. Only an SSID, which may hold any byte,
    // can have one: leave it out rather than fail to register.
    for (const unsigned char *c = (const unsigned char *)value; *c; c++) {
        if (*c < 0x20) return;
    }
    if (!*metadata) {
        *metadata = cJSON_CreateObject();
        if (!*metadata) return;
        cJSON_AddItemToObject(params, "metadata", *metadata);
    }
    cJSON_AddStringToObject(*metadata, key, value);
}

static char *build_register_json(void) {
    char wifi_ssid[sizeof(s_wifi_ssid)];
    copy_wifi_ssid(wifi_ssid, sizeof(wifi_ssid));

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "req");
    char uuid[40];
    make_uuid(uuid, sizeof(uuid));
    cJSON_AddStringToObject(root, "id", uuid);
    // Remember this id so the session loop can detect the register reply
    // (see s_register_req_id).
    strncpy(s_register_req_id, uuid, sizeof(s_register_req_id) - 1);
    s_register_req_id[sizeof(s_register_req_id) - 1] = '\0';
    cJSON_AddStringToObject(root, "method", "link.register");
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "node_id", s_node_id);
    cJSON_AddStringToObject(params, "display_name", s_display_name);
    cJSON_AddStringToObject(params, "platform", "esp32");
    const esp_app_desc_t *desc = esp_app_get_description();
    cJSON_AddStringToObject(params, "version", desc ? desc->version : "unknown");
    // "gadget" unless the product names its family; model_id is the board's
    // overlay id (register_family.h).
    cJSON_AddStringToObject(params, "device_family", register_device_family());
    cJSON_AddStringToObject(params, "model_id", register_model_id());
    cJSON_AddBoolToObject(params, "is_wakeup_supported", false);
    cJSON *metadata = nullptr;
    // metadata.model_name, once: the board's short product name where its
    // overlay sets one (StopWatch, Watcher, ...,
    // CONFIG_HOMEHUB_MODEL_NAME), so the agent names the gadget in hand; else
    // the model name every overlay sets (CONFIG_MUSE_DEVICE_MODEL_NAME).
    if (register_model_name()[0]) {
        add_register_metadata_string(&metadata, params, "model_name", register_model_name());
    } else {
        add_register_metadata_string(&metadata, params, "model_name",
                                     CONFIG_MUSE_DEVICE_MODEL_NAME);
    }
    add_register_metadata_string(&metadata, params, "network_ssid", wifi_ssid);

    // DeskBot: only the two commands every Link registers (no tunnel,
    // display, voice or board commands), with device.health's description
    // cut to what DeskBot reports.
    cJSON *commands = cJSON_CreateObject();
    add_command(commands, "device.health",
                "Report Link health: uptime, free memory, Wi-Fi network and "
                "firmware version (battery fields are null: not measured here)",
                nullptr, nullptr);
    add_command(commands, "device.guide",
                "This device's usage guide (Markdown): what it is, its "
                "controls and limits.", nullptr, nullptr);

    cJSON_AddItemToObject(params, "commands_v2", commands);
    cJSON_AddItemToObject(root, "params", params);

    // cJSON_PrintUnformatted grows its buffer by doubling, holding the old
    // one each time, so ~2 KB of JSON briefly needs ~6 KB of byte-addressable
    // heap. Right after the handshake there is often not that much, so print
    // into one buffer sized to fit instead.
    char *json = nullptr;
    for (int size = 2048; size <= 8192 && !json; size += 512) {
        // DeskBot: PSRAM first (internal RAM is short); free() takes either.
        json = (char *)heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                               MALLOC_CAP_DEFAULT);
        if (!json) break;
        if (!cJSON_PrintPreallocated(root, json, size, false)) {
            free(json);
            json = nullptr;
        }
    }
    cJSON_Delete(root);
    return json;
}

// ---- Async results ---------------------------------------------------------

// Queued result from an asynchronous command.
static void queue_result(noise_ctrl_session_generation_t session_generation,
                         const char *request_id, cJSON *result) {
    if (!session_generation || !s_result_q || !request_id) {
        cJSON_Delete(result);
        return;
    }
    pending_result pr;
    pr.session_generation = session_generation;
    pr.request_id = strdup(request_id);
    pr.result = result;
    pr.queued_us = esp_timer_get_time();
    if (pr.request_id == nullptr) {
        cJSON_Delete(result);
        return;
    }
    if (xQueueSend(s_result_q, &pr, pdMS_TO_TICKS(100)) != pdTRUE) {
        free(pr.request_id);
        cJSON_Delete(result);
        ESP_LOGW(TAG, "result queue full, dropping result for %s", request_id);
    }
}

extern "C" cJSON *noise_ctrl_device_health_json(bool for_bug_report) {
    char wifi_ssid[sizeof(s_wifi_ssid)];
    copy_wifi_ssid(wifi_ssid, sizeof(wifi_ssid));

    cJSON *health = cJSON_CreateObject();
    cJSON_AddStringToObject(health, "overall", "ok");
    cJSON_AddItemToObject(health, "levels", cJSON_CreateObject());
    cJSON_AddItemToObject(health, "critical", cJSON_CreateArray());
    cJSON *warnings = cJSON_CreateArray();
    cJSON_AddItemToObject(health, "warnings", warnings);

    cJSON *metrics = cJSON_CreateObject();
    cJSON_AddNumberToObject(metrics, "uptime_seconds",
                            esp_timer_get_time() / 1000000);
    cJSON_AddNumberToObject(metrics, "heap_free_internal",
                            heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(metrics, "heap_free_psram",
                            heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON *battery_pct = nullptr, *battery_mv = nullptr;
    cJSON *charging = nullptr, *usb_power = nullptr;
    // DeskBot: no battery reading from the session task (the AXP2101 is on the
    // main loop's I2C bus), so these stay null.
    cJSON_AddItemToObject(metrics, "battery_pct",
                          battery_pct ? battery_pct : cJSON_CreateNull());
    cJSON_AddItemToObject(metrics, "battery_mv",
                          battery_mv ? battery_mv : cJSON_CreateNull());
    cJSON_AddItemToObject(metrics, "charging",
                          charging ? charging : cJSON_CreateNull());
    cJSON_AddItemToObject(metrics, "usb_power",
                          usb_power ? usb_power : cJSON_CreateNull());
    cJSON_AddItemToObject(health, "metrics", metrics);
    (void)warnings;   // DeskBot: no connectivity history or device-key state to report
    if (!for_bug_report && wifi_ssid[0]) {
        cJSON_AddStringToObject(health, "network_ssid", wifi_ssid);
    }
    const esp_app_desc_t *desc = esp_app_get_description();
    cJSON_AddStringToObject(health, "version",
                            desc ? desc->version : "unknown");
    return health;
}

static void send_device_health(
    noise_ctrl_session_generation_t session_generation,
    const char *request_id) {
    cJSON *health = noise_ctrl_device_health_json(false);
    if (!health) return;
    char *payload = cJSON_PrintUnformatted(health);
    cJSON_Delete(health);
    if (!payload) return;

    cJSON *result = cJSON_CreateObject();
    cJSON_AddBoolToObject(result, "ok", true);
    cJSON_AddStringToObject(result, "payload_json", payload);
    free(payload);
    queue_result(session_generation, request_id, result);
}

static void send_device_guide(
    noise_ctrl_session_generation_t session_generation,
    const char *request_id) {
    cJSON *result = cJSON_CreateObject();
    cJSON *payload = cJSON_AddObjectToObject(result, "payload");
    cJSON *guide = cJSON_CreateStringReference(muse_device_guide_md);
    if (!cJSON_AddBoolToObject(result, "ok", true) || !payload
        || !cJSON_AddStringToObject(payload, "format", "markdown")
        || !cJSON_AddItemToObject(payload, "guide", guide)) {
        cJSON_Delete(guide);
        cJSON_Delete(result);
        result = cJSON_CreateObject();
        cJSON *error = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "ok", false);
        cJSON_AddStringToObject(error, "code", "out_of_memory");
        cJSON_AddStringToObject(error, "message", "could not build the device guide");
        if (!cJSON_AddItemToObject(result, "error", error)) cJSON_Delete(error);
    }
    queue_result(session_generation, request_id, result);
}

static void handle_invoke_request(
    const char *data, size_t len,
    noise_ctrl_session_generation_t session_generation) {
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (!root) {
        return;
    }

    cJSON *type_j = cJSON_GetObjectItem(root, "type");
    if (cJSON_IsString(type_j) && strcmp(type_j->valuestring, "event") == 0) {
        cJSON *event = cJSON_GetObjectItem(root, "event");
        if (cJSON_IsString(event)
            && (strcmp(event->valuestring, "link.unpaired") == 0
                || strcmp(event->valuestring, "node.unpaired") == 0)) {
            ESP_LOGW(TAG, "received link.unpaired event from server");
            notify_status("ws_unpaired");
        }
        cJSON_Delete(root);
        return;
    }

    cJSON *method = cJSON_GetObjectItem(root, "method");
    if (!cJSON_IsString(method) || !method->valuestring
        || strcmp(method->valuestring, "link.invoke") != 0) {
        cJSON_Delete(root);
        return;
    }

    cJSON *id_j = cJSON_GetObjectItem(root, "id");
    cJSON *cmd_j = cJSON_GetObjectItem(root, "command");
    cJSON *cmd_params = cJSON_GetObjectItem(root, "params");
    const char *request_id = (cJSON_IsString(id_j) && id_j->valuestring)
                             ? id_j->valuestring : nullptr;
    const char *command = (cJSON_IsString(cmd_j) && cmd_j->valuestring)
                          ? cmd_j->valuestring : "";
    if (!cJSON_IsObject(cmd_params)) cmd_params = nullptr;
    (void)cmd_params;   // DeskBot: no command callback takes them

    if (!request_id) {
        cJSON_Delete(root);
        return;
    }

    ESP_LOGI(TAG, "invoke request: command=%s", command);

    if (strcmp(command, "device.health") == 0) {
        send_device_health(session_generation, request_id);
    } else if (strcmp(command, "device.guide") == 0) {
        send_device_guide(session_generation, request_id);
    } else {
        char msg[128];
        snprintf(msg, sizeof(msg), "unsupported command: %s", command);
        cJSON *result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "ok", false);
        cJSON *error = cJSON_CreateObject();
        cJSON_AddStringToObject(error, "code", "unsupported");
        cJSON_AddStringToObject(error, "message", msg);
        cJSON_AddItemToObject(result, "error", error);
        queue_result(session_generation, request_id, result);
    }
    cJSON_Delete(root);
}

// ---- result → JSON envelope -------------------------------------------------

static char *wrap_result_json(const char *request_id, cJSON *result) {
    cJSON *root = cJSON_CreateObject();
    auto fail = [&]() -> char * {
        cJSON_Delete(root);
        cJSON_Delete(result);
        return nullptr;
    };
    if (!root || !cJSON_AddStringToObject(root, "method", "link.result")
        || !cJSON_AddStringToObject(root, "id", request_id)) return fail();

    cJSON *ok_j = cJSON_DetachItemFromObject(result, "ok");
    if (ok_j && !cJSON_AddItemToObject(root, "ok", ok_j)) {
        cJSON_Delete(ok_j);
        return fail();
    }

    cJSON *payload = cJSON_DetachItemFromObject(result, "payload");
    if (!payload) {
        cJSON *payload_json = cJSON_GetObjectItem(result, "payload_json");
        if (cJSON_IsString(payload_json) && payload_json->valuestring)
            payload = cJSON_Parse(payload_json->valuestring);
    }
    if (payload && !cJSON_AddItemToObject(root, "payload", payload)) {
        cJSON_Delete(payload);
        return fail();
    }

    cJSON *error = cJSON_DetachItemFromObject(result, "error");
    if (error) {
        cJSON *msg = cJSON_GetObjectItem(error, "message");
        if (cJSON_IsString(msg) && msg->valuestring) {
            if (!cJSON_AddStringToObject(root, "error", msg->valuestring)) {
                cJSON_Delete(error);
                return fail();
            }
        }
        cJSON_Delete(error);
    }

    cJSON_Delete(result);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}

// ---- Reconnect policy (mirrors raw_tunnel) ----------------------------------

// DeskBot: keyless sessions only, so none of the device-key results.
enum session_result_t {
    SESSION_OK,
    SESSION_FAILED,
    SESSION_AUTH_FAILED,
};

static bool update_reconnect_policy(session_result_t result,
                                    uint64_t up_ms,
                                    uint32_t *backoff_ms,
                                    uint8_t *short_failures) {
    if (result == SESSION_AUTH_FAILED) {
        *short_failures = 0;
        *backoff_ms = RECONNECT_AUTH_FAILED_MS;
        return false;
    }
    if (up_ms > STABLE_SESSION_MS) {
        *short_failures = 0;
        *backoff_ms = RECONNECT_MIN_MS;
        return false;
    }
    if (*short_failures < UINT8_MAX) (*short_failures)++;
    *backoff_ms *= 2;
    if (*backoff_ms > RECONNECT_MAX_MS) *backoff_ms = RECONNECT_MAX_MS;
    if (*short_failures >= VM_REFRESH_FAILURES) {
        *short_failures = 0;
        return true;
    }
    return false;
}

static void reconnect_delay(uint32_t delay_ms) {
    while (s_running && delay_ms > 0) {
        uint32_t step = delay_ms < RECONNECT_DELAY_STEP_MS
                        ? delay_ms : RECONNECT_DELAY_STEP_MS;
        vTaskDelay(pdMS_TO_TICKS(step));
        delay_ms -= step;
    }
}

// A wait at a random point in [ms, ms + ms/4]: devices dropped together (a VM
// or ingress restart) don't all reconnect in the same instant, and no wait is
// shorter than its policy's (the 60 s after a refused session, say).
static uint32_t jittered_ms(uint32_t ms) {
    uint32_t quarter = ms / 4;
    return ms + (quarter ? esp_random() % (quarter + 1) : 0);
}

// ---- Session loop -----------------------------------------------------------

// A control-stream message cut across BodyChunks, held for its session until
// the rest arrives. Bytes of one message held at most: one longer is skipped
// whole (logged), so the stream stays in step.
static constexpr uint32_t kCtrlRxMaxHeld = 32 * 1024;
static struct {
    noise_ctrl_session_generation_t generation;
    uint8_t head[4];       // a length prefix cut short
    size_t head_len;
    uint8_t *body;         // a message cut short: body_have of body_len bytes
    uint32_t body_len, body_have;
    uint32_t skip;         // bytes left of a message too long to hold
} s_ctrl_rx;

// The session ended: free a message it left cut short.
static void drop_held_control_message(void) {
    free(s_ctrl_rx.body);
    s_ctrl_rx = {};
}

// Process one inbound RX body-chunk message from the server. The Noise layer
// gives us reassembled service frames; inside is a stream-1 BodyChunk whose
// data carries u32-LE prefixed JSON messages. The stream is bytes: a message
// may start in one BodyChunk and end in a later one (the Linux client buffers
// it the same way), so a partial one waits for the rest, for this session
// only.
static void process_inbound_body_chunk(
    ConstByteSpan data,
    noise_ctrl_session_generation_t session_generation) {
    auto &rx = s_ctrl_rx;
    if (rx.generation != session_generation) {
        drop_held_control_message();
        rx.generation = session_generation;
    }
    auto handle = [&](const uint8_t *p, uint32_t msg_len) {
        // Detect the link.register reply (id matches our request).
        if (!s_register_acked && s_register_req_id[0]) {
            cJSON *msg = cJSON_ParseWithLength(
                reinterpret_cast<const char *>(p), msg_len);
            if (msg) {
                cJSON *id = cJSON_GetObjectItem(msg, "id");
                if (cJSON_IsString(id) && id->valuestring
                    && strcmp(id->valuestring, s_register_req_id) == 0) {
                    cJSON *failure = cJSON_GetObjectItem(msg, "error");
                    if (failure && !cJSON_IsNull(failure) && !cJSON_IsFalse(failure)) {
                        // Not registered, so the Muse can't invoke this device.
                        cJSON *reason = cJSON_IsObject(failure)
                            ? cJSON_GetObjectItem(failure, "message") : failure;
                        s_register_rejected = true;   /* answered: nothing waits for it any more */
                        ESP_LOGE(TAG, "link.register rejected: %s",
                                 cJSON_IsString(reason) && reason->valuestring
                                     ? reason->valuestring : "no reason given");
                    } else {
                        s_register_acked = true;
                        ESP_LOGI(TAG, "link.register acked");
                        cJSON *type = cJSON_GetObjectItem(msg, "type");
                        cJSON *reply = cJSON_GetObjectItem(msg, "result");
                        cJSON *status = cJSON_GetObjectItem(reply, "status");
                        s_heartbeat_registered = cJSON_IsString(type)
                            && strcmp(type->valuestring, "res") == 0
                            && cJSON_IsString(status)
                            && strcmp(status->valuestring, "registered") == 0
                            && !failure;
                    }
                    // DeskBot: noise_ctrl_link_status().
                    portENTER_CRITICAL(&s_stat_lock);
                    s_stat.registered = s_register_acked;
                    s_stat.register_rejected = s_register_rejected;
                    portEXIT_CRITICAL(&s_stat_lock);
                }
                cJSON_Delete(msg);
            }
        }
        handle_invoke_request(reinterpret_cast<const char *>(p), msg_len,
                              session_generation);
    };
    // A message of msg_len bytes whose first bytes come next: held, or
    // skipped if it can't be.
    auto start_partial = [&](uint32_t msg_len) {
        rx.body = msg_len <= kCtrlRxMaxHeld ? static_cast<uint8_t *>(malloc(msg_len)) : nullptr;
        if (!rx.body) {
            ESP_LOGW(TAG, "inbound control message of %u bytes too long to hold; skipping it",
                     (unsigned)msg_len);
            rx.skip = msg_len;
            return;
        }
        rx.body_len = msg_len;
        rx.body_have = 0;
    };
    const uint8_t *p = data.data();
    size_t remaining = data.size();

    while (remaining > 0) {
        if (rx.skip) {
            size_t n = remaining < rx.skip ? remaining : rx.skip;
            rx.skip -= static_cast<uint32_t>(n);
            p += n;
            remaining -= n;
            continue;
        }
        if (rx.body) {
            size_t n = rx.body_len - rx.body_have;
            if (n > remaining) n = remaining;
            memcpy(rx.body + rx.body_have, p, n);
            rx.body_have += static_cast<uint32_t>(n);
            p += n;
            remaining -= n;
            if (rx.body_have == rx.body_len) {
                handle(rx.body, rx.body_len);
                free(rx.body);
                rx.body = nullptr;
            }
            continue;
        }
        uint32_t msg_len;
        if (rx.head_len || remaining < 4) {
            size_t n = 4 - rx.head_len;
            if (n > remaining) n = remaining;
            memcpy(rx.head + rx.head_len, p, n);
            rx.head_len += n;
            p += n;
            remaining -= n;
            if (rx.head_len < 4) break;
            rx.head_len = 0;
            msg_len = static_cast<uint32_t>(rx.head[0])
                    | (static_cast<uint32_t>(rx.head[1]) << 8)
                    | (static_cast<uint32_t>(rx.head[2]) << 16)
                    | (static_cast<uint32_t>(rx.head[3]) << 24);
        } else {
            msg_len = static_cast<uint32_t>(p[0])
                    | (static_cast<uint32_t>(p[1]) << 8)
                    | (static_cast<uint32_t>(p[2]) << 16)
                    | (static_cast<uint32_t>(p[3]) << 24);
            p += 4;
            remaining -= 4;
        }
        if (msg_len > remaining) {
            start_partial(msg_len);
            continue;
        }
        if (msg_len > 0) handle(p, msg_len);
        p += msg_len;
        remaining -= msg_len;
    }
}

// One turn of the control stream's sender, the same over either transport.
// It keeps exactly one control message in flight across loop turns: a paused
// slot prevents dequeue/serialization of the next result. A stale message is
// dropped first. Unreachable today: the generations come from the same
// session local, so they cannot diverge. Kept deliberately — if generation
// ownership ever moves, its absence would send a stale result on a new
// session, silently and without a test to catch it. Then the heartbeat when
// it's due, the next result, and at most one BodyChunk. False if a send
// failed: the session is over.
template <typename Session>
static bool control_tx_step(esp_tls_t *tls, Session &session, pending_json_body &control_tx,
                            noise_ctrl_session_generation_t session_generation,
                            bool &heartbeat_sent, uint64_t &last_heartbeat_us,
                            uint8_t *svc_scratch, uint8_t *env_scratch, uint8_t *ws_buf,
                            bool *did, uint64_t *last_activity_us) {
    if (control_tx.json && !noise_ctrl_session_is_current(
            control_tx.session_generation, session_generation)) {
        clear_pending_json_body(control_tx);
    }
    // DeskBot: session.ping (noise_ctrl_ping()) sends one now, as
    // noise_ctrl_ble_ping() does on the BLE device session.
    bool ping = s_heartbeat_registered && s_ping_asked.exchange(false);
    if (!control_tx.json &&
        (ping || noise_ctrl_heartbeat_due(s_heartbeat_registered, heartbeat_sent,
                                          esp_timer_get_time(), last_heartbeat_us))) {
        char *json = strdup("{\"method\":\"link.heartbeat\"}");
        if (json) {
            control_tx = {json, strlen(json), 0, false, session_generation};
            control_tx.is_heartbeat = true;
        }
    }
    pending_result pr;
    while (!control_tx.json && (!tx_needs_dma_reserve<Session>::value || noise_tx_has_dma_headroom(nullptr))
           && xQueueReceive(s_result_q, &pr, 0) == pdTRUE) {
        if (!noise_ctrl_session_is_current(
                pr.session_generation, session_generation)) {
            ESP_LOGW(TAG, "dropping invoke result from stale control session");
            free(pr.request_id);
            cJSON_Delete(pr.result);
            continue;
        }
        // wrap_result_json consumes the result tree. Retain its output
        // directly; there is no second whole-message allocation/copy.
        char *json = wrap_result_json(pr.request_id, pr.result);
        free(pr.request_id);
        if (json) {
            control_tx = {json, strlen(json), 0, false, session_generation};
        }
    }
    if (control_tx.json) {
        size_t old_offset = control_tx.json_offset;
        bool old_prefix_sent = control_tx.prefix_sent;
        auto status = send_json_body_chunk(
            tls, session, control_tx, svc_scratch, env_scratch, ws_buf);
        if (status == json_send_status::Failed) {
            if (control_tx.is_heartbeat) {
                ESP_LOGW(TAG, "heartbeat send failed");
            }
            return false;
        }
        if (!control_tx.is_heartbeat &&
            (control_tx.json_offset != old_offset
             || control_tx.prefix_sent != old_prefix_sent)) {
            *did = true;
            *last_activity_us = esp_timer_get_time();
        }
        if (status == json_send_status::Complete) {
            if (control_tx.is_heartbeat) {
                heartbeat_sent = true;
                last_heartbeat_us = esp_timer_get_time();
                portENTER_CRITICAL(&s_stat_lock);
                s_stat.last_heartbeat_us = static_cast<int64_t>(last_heartbeat_us);
                portEXIT_CRITICAL(&s_stat_lock);
            }
            ESP_LOGI(TAG, "sent %s (%u bytes)",
                     control_tx.is_registration ? "link.register" :
                     control_tx.is_heartbeat ? "link.heartbeat" :
                     "control message",
                     (unsigned)control_tx.json_len);
            clear_pending_json_body(control_tx);
        }
    }
    return true;
}

// The session loop's pause after a turn with nothing to do: a tick while
// traffic is recent, then until the server sends something, for at most
// IDLE_POLL_MS (DeskBot: no power save). What the session sends
// comes from queues that can't wake the wait, hence the cap. Polling every
// tick when quiet cost about a tenth of a core, taken from drawing the avatar.
static void idle_wait(esp_tls_t *tls, uint64_t last_busy_us) {
    uint64_t quiet_us = esp_timer_get_time() - last_busy_us;
    int fd = -1;
    if (quiet_us < IDLE_QUIET_MS * 1000ULL || esp_tls_get_bytes_avail(tls) > 0
        || esp_tls_get_conn_sockfd(tls, &fd) != ESP_OK || fd < 0) {
        vTaskDelay(1);
        return;
    }
    int ms = IDLE_POLL_MS;
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(fd, &rd);
    struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
    lwip_select(fd + 1, &rd, nullptr, nullptr, &tv);
}

// Link's control stream ends (end_body on its Response or a BodyChunk) only
// when the VM closes this device's control channel. The device is then no
// longer registered, and nothing else would notice: WebSocket pongs keep the
// connection looking alive. End the session so it reconnects and registers
// again.
static bool control_stream_ended(const DecodedServiceFrame &frame) {
    if (frame.stream_id != CTRL_STREAM_ID) return false;
    if (frame.kind == ServiceFrameKind::BodyChunk) return frame.body_chunk.end_body;
    if (frame.kind == ServiceFrameKind::Response) return frame.response.end_body;
    return false;
}

// One whole service frame from the VM: the control stream (DeskBot: no
// extra daemon requests, identity reply or tunnel). False if it ends the
// session (the control stream reset or refused), with *end_reason (when
// given) saying why.
static bool dispatch_inbound_frame(const DecodedServiceFrame &frame,
                                   noise_ctrl_session_generation_t session_generation,
                                   const char **end_reason = nullptr) {
    if (frame.kind == ServiceFrameKind::BodyChunk) {
        process_inbound_body_chunk(frame.body_chunk.data,
                                   session_generation);
        if (frame.stream_id == CTRL_STREAM_ID && frame.body_chunk.end_body) {
            // The VM ended the control stream: nothing more can come on it, so the session ends.
            ESP_LOGW(TAG, "server ended the control stream");
            return false;
        }
    } else if (frame.kind == ServiceFrameKind::Reset) {
        ESP_LOGW(TAG, "server reset stream %lld",
                 (long long)frame.stream_id);
        if (end_reason) *end_reason = "server reset control stream";
        return false;
    } else if (frame.kind == ServiceFrameKind::Response) {
        ESP_LOGI(TAG, "got response status=%d on stream %lld",
                 frame.response.status, (long long)frame.stream_id);
        if (frame.response.status == 200 && frame.stream_id == CTRL_STREAM_ID && frame.response.end_body) {
            // Its inline messages first (a final node.unpaired among them), as a BodyChunk's above.
            process_inbound_body_chunk(frame.response.body, session_generation);
            ESP_LOGW(TAG, "server ended the control stream in its response");   // as a BodyChunk's end_body above
            return false;
        }
        if (frame.response.status != 200) {
            ESP_LOGE(TAG, "server rejected the control stream: %d",
                     frame.response.status);
            if (end_reason) *end_reason = "server rejected the control stream";
            return false;
        } else if (frame.stream_id == CTRL_STREAM_ID) {
            // A Response's inline body carries messages too.
            process_inbound_body_chunk(frame.response.body, session_generation);
        }
    }
    return true;
}

// Connectivity history: failed attempts between sessions are summarized in
// the next session_up rather than recorded one by one. noise_ctrl_task-owned.
static uint32_t s_failed_attempts = 0;
static const char *s_last_attempt_failure = "";
static uint64_t s_session_down_us = 0;

static void note_attempt_failed(const char *reason) {
    ++s_failed_attempts;
    s_last_attempt_failure = reason;
    // DeskBot: noise_ctrl_link_status() (no connectivity history here).
    portENTER_CRITICAL(&s_stat_lock);
    s_stat.failed_attempts = s_failed_attempts;
    portEXIT_CRITICAL(&s_stat_lock);
    stat_set_end(reason);
}

static session_result_t run_session(void) {
    session_result_t result = SESSION_FAILED;
    const char *end_reason = "stopped";
    uint64_t session_up_us = 0;
    uint8_t *ws_buf = nullptr, *rx_buf = nullptr;
    uint8_t *svc_scratch = nullptr, *env_scratch = nullptr;
    uint8_t *tf_scratch = nullptr, *sr_scratch = nullptr;
    noise_ctrl_session_generation_t session_generation = 0;
    pending_json_body control_tx;

    // 0. DeskBot: keyless only (no device-key handshake in this build).

    // 1. TLS connect. One copy of the host for the whole handshake: setup can
    // rewrite s_noise_host from another task (noise_ctrl_set_host()), and a
    // kept session must be filed under the host it was made with.
    char *tls_host = strdup(s_noise_host);
    esp_tls_t *tls = tls_host ? esp_tls_init() : nullptr;
    if (!tls) {
        free(tls_host);
        ESP_LOGE(TAG, "esp_tls_init failed");
        note_attempt_failed("TLS init failed");
        return SESSION_FAILED;
    }
    esp_tls_cfg_t cfg = {};
    cfg.crt_bundle_attach = esp_crt_bundle_attach;   // a fallback full handshake verifies as always
    cfg.timeout_ms = 15000;
    int64_t tls_t0 = esp_timer_get_time();

    int r = network_proxy_tls_connect(tls_host, static_cast<int>(strlen(tls_host)),
                                  NOISE_PORT, &cfg, tls);
    if (r != 1) {
        ESP_LOGE(TAG, "TLS connect failed: %d", r);
        esp_tls_conn_destroy(tls);
        free(tls_host);
        note_attempt_failed("TLS connect failed");
        return SESSION_FAILED;
    }
    {
        bool offered = false;   // DeskBot: no TLS session resumption
        ESP_LOGI(TAG, "TLS connected to %s:%d (vm_id=%s) in %lld ms%s", tls_host, NOISE_PORT, s_vm_id,
                 (long long)((esp_timer_get_time() - tls_t0) / 1000), offered ? ", last session offered" : "");
        free(tls_host);
    }
    // Send each write at once (Nagle's algorithm delayed small writes until
    // everything sent before was acknowledged). Every write here is a whole
    // TLS record, so this adds no tiny segments.
    {
        int fd = -1, one = 1;
        if (esp_tls_get_conn_sockfd(tls, &fd) != ESP_OK || fd < 0
            || setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)) != 0) {
            ESP_LOGW(TAG, "TCP_NODELAY not set on the Muse connection");
        }
    }

    // 2. WebSocket upgrade
    noise_upgrade_result_t upgrade = ws_upgrade(tls);
    if (upgrade != NOISE_UPGRADE_OK) {
        esp_tls_conn_destroy(tls);
        // The edge refusing our bearer is an auth failure, not a network
        // blip. Saying so takes the 60s auth backoff instead of the 15s
        // network cap, and raises ws_auth_failed so the owner (DeskBot:
        // muse_control.cc) re-fetches the token from fetch_vms — the only
        // thing that can actually fix it.
        note_attempt_failed(upgrade == NOISE_UPGRADE_AUTH_REJECTED
                                ? "WebSocket upgrade auth rejected"
                                : "WebSocket upgrade failed");
        return upgrade == NOISE_UPGRADE_AUTH_REJECTED ? SESSION_AUTH_FAILED
                                                     : SESSION_FAILED;
    }
    ESP_LOGI(TAG, "WebSocket upgraded to %s", NOISE_PATH);

    // Allocate session-scoped buffers
    PsaCryptoBackend crypto;
    ClientSession session(crypto);

    // WS_HEADROOM in front of the payload for its frame header; the buffer is
    // cache-line aligned so the payload Noise seals in place is too.
    size_t ws_buf_size = WS_HEADROOM + WS_BUF_SIZE;
    ws_buf = static_cast<uint8_t *>(heap_caps_aligned_alloc(
        WS_HEADROOM, ws_buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!ws_buf) ws_buf = static_cast<uint8_t *>(heap_caps_aligned_alloc(
        WS_HEADROOM, ws_buf_size, MALLOC_CAP_8BIT));

    rx_buf = static_cast<uint8_t *>(
        heap_caps_malloc(WS_RX_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!rx_buf) rx_buf = static_cast<uint8_t *>(malloc(WS_RX_BUF_SIZE));

    // Crypto/framing scratch. PSRAM-preferred (with a heap fallback) so the
    // buffers don't land in internal SRAM — anything under
    // CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL would otherwise be served from the
    // scarce internal pool that WiFi/TLS/lwIP also need.
    svc_scratch = static_cast<uint8_t *>(
        heap_caps_malloc(OUT_SVC_SCRATCH, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!svc_scratch) svc_scratch = static_cast<uint8_t *>(malloc(OUT_SVC_SCRATCH));
    env_scratch = static_cast<uint8_t *>(
        heap_caps_malloc(OUT_ENV_SCRATCH, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!env_scratch) env_scratch = static_cast<uint8_t *>(malloc(OUT_ENV_SCRATCH));
    tf_scratch = static_cast<uint8_t *>(
        heap_caps_malloc(SVC_FRAME_SCRATCH, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!tf_scratch) tf_scratch = static_cast<uint8_t *>(malloc(SVC_FRAME_SCRATCH));
    sr_scratch = static_cast<uint8_t *>(
        heap_caps_malloc(SVC_FRAME_SCRATCH, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!sr_scratch) sr_scratch = static_cast<uint8_t *>(malloc(SVC_FRAME_SCRATCH));

    if (!ws_buf || !rx_buf || !svc_scratch || !env_scratch
        || !tf_scratch || !sr_scratch) {
        ESP_LOGE(TAG, "session buffer alloc failed");
        end_reason = "session buffer alloc failed";
        goto cleanup;
    }

    {  // Scoped block for event loop — avoids goto crossing variable init.

    // 3. Noise handshake (DeskBot: keyless only).
    if (!noise_handshake(tls, session, ws_buf, ws_buf_size)) {
        ESP_LOGE(TAG, "Noise handshake failed");
        result = SESSION_AUTH_FAILED;
        end_reason = "Noise handshake failed";
        goto cleanup;
    }
    session_generation = noise_ctrl_next_session_generation(
        s_session_generation_counter);
    s_session_generation_counter = session_generation;

    // 4. Open POST /api/gadget/control stream
    {
        ApplicationRequestView req;
        req.verb = StringView("POST");
        req.path = StringView(GADGET_CONTROL_PATH);
        req.end_body = false;

        auto open_sws = session.StartOutboundApplicationRequest(
            GADGET_SERVICE, CTRL_STREAM_ID, req,
            ByteSpan(svc_scratch, OUT_SVC_SCRATCH),
            ByteSpan(env_scratch, OUT_ENV_SCRATCH));
        if (!open_sws.ok()) {
            ESP_LOGE(TAG, "StartOutboundApplicationRequest failed: %s",
                     open_sws.status().str());
            end_reason = "control stream open failed";
            goto cleanup;
        }
        if (!flush_outbound(tls, session, ws_buf)) {
            end_reason = "control stream open failed";
            goto cleanup;
        }
        ESP_LOGI(TAG, "opened POST /api/gadget/control stream");
    }

    // Drain any stale results from previous sessions, including retained JSON.
    clear_pending_json_body(control_tx);
    pending_result stale;
    while (xQueueReceive(s_result_q, &stale, 0) == pdTRUE) {
        free(stale.request_id);
        cJSON_Delete(stale.result);
    }

    // 5. Queue link.register in the same slot as results so it too can pause
    // under DMA pressure while the event loop services RX and WS keepalives.
    {
        s_register_acked = false;
        s_register_rejected = false;
        s_heartbeat_registered = false;
        s_ping_asked = false;
        char *reg_json = build_register_json();
        if (!reg_json) {
            ESP_LOGE(TAG, "could not build link.register: int=%u/%u dma=%u/%u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
            end_reason = "link.register build failed";
            goto cleanup;
        }
        control_tx = {reg_json, strlen(reg_json), 0, false, session_generation};
        control_tx.is_registration = true;
    }

    // Switch to non-blocking for the event loop
    {
        int sockfd = -1;
        if (esp_tls_get_conn_sockfd(tls, &sockfd) != ESP_OK || sockfd < 0) {
            ESP_LOGE(TAG, "get_conn_sockfd failed");
            end_reason = "socket setup failed";
            goto cleanup;
        }
        int flags = lwip_fcntl(sockfd, F_GETFL, 0);
        lwip_fcntl(sockfd, F_SETFL, flags | O_NONBLOCK);
    }

    // A keyless session is up once its handshake is (a keyed one, not in
    // this build, once the VM sends something over it).
    bool announced = false;
    session_result_t closed_result = SESSION_FAILED;
    auto announce_session_up = [&]() {
        announced = true;
        s_connected = true;
        notify_status("ws_connected");
        session_up_us = esp_timer_get_time();
        if (s_failed_attempts) {
            ESP_LOGI(TAG, "session established after %us: %u failed attempts, last: %s",
                     (unsigned)((session_up_us - s_session_down_us) / 1000000),
                     (unsigned)s_failed_attempts, s_last_attempt_failure);
        } else {
            ESP_LOGI(TAG, "session established");
        }
        s_failed_attempts = 0;
        // DeskBot: noise_ctrl_link_status().
        portENTER_CRITICAL(&s_stat_lock);
        s_stat.connected = true;
        s_stat.registered = false;
        s_stat.register_rejected = false;
        s_stat.sessions++;
        s_stat.failed_attempts = 0;
        s_stat.up_since_us = static_cast<int64_t>(session_up_us);
        s_stat.last_rx_us = static_cast<int64_t>(session_up_us);
        portEXIT_CRITICAL(&s_stat_lock);
    };
    announce_session_up();

    HeaderView hdr_storage[16];
    bool error = false;
    uint64_t last_activity_us = esp_timer_get_time();
    // last_rx_us tracks inbound liveness (app frames + keepalive pongs),
    // distinct from last_activity_us which also counts our TX.
    uint64_t last_rx_us = last_activity_us;
    uint64_t last_ws_ping_us = 0;
    bool heartbeat_sent = false;
    uint64_t last_heartbeat_us = 0;
    int64_t dma_held_since_us = 0, dma_held_warned_us = 0;
    uint64_t last_busy_us = esp_timer_get_time();

    while (!error && s_running) {
        bool did = false;

        // RX: read the waiting inbound WS frames (non-blocking): pings and
        // pongs, then at most one control-stream frame per turn (DeskBot: no
        // tunnel data to drain).
        bool rx_drain = true;  // cleared by a control-stream frame
        while (rx_drain) {
            ssize_t n = ws_recv_frame_nonblock(tls, rx_buf, WS_RX_BUF_SIZE);
            if (n > 0) {
                did = true;
                last_activity_us = esp_timer_get_time();
                last_rx_us = last_activity_us;

                auto inbound = session.ProcessInboundWebSocketPayload(
                    ConstByteSpan(rx_buf, static_cast<size_t>(n)),
                    ByteSpan(tf_scratch, SVC_FRAME_SCRATCH),
                    ByteSpan(sr_scratch, SVC_FRAME_SCRATCH),
                    Span<HeaderView>(hdr_storage, 16));

                if (!inbound.ok()) {
                    ESP_LOGW(TAG, "ProcessInbound failed: %s", inbound.status.str());
                    end_reason = "inbound frame rejected";
                    error = true;
                    break;
                }
                if (!announced) announce_session_up();
                if (inbound.frame_status == InboundFrameStatus::Complete) {
                    rx_drain = false;
                    if (!dispatch_inbound_frame(inbound.frame, session_generation, &end_reason)) {
                        error = true;
                        break;
                    }
                    if (control_stream_ended(inbound.frame)) {
                        ESP_LOGW(TAG, "server ended " GADGET_CONTROL_PATH);
                        end_reason = "server ended control stream";
                        error = true;
                        break;
                    }
                }
            } else if (n == 0) {
                ESP_LOGI(TAG, "peer closed");
                end_reason = "server closed connection";
                error = true;
                break;
            } else if (n == NOISE_DEVICE_KEY_WS_RECV_CLOSED) {
                // A keyless session: any close is the server closing.
                end_reason = "server closed connection";
                error = true;
                break;
            } else if (n == -1) {
                ESP_LOGW(TAG, "rx error");
                end_reason = "socket read error";
                error = true;
                break;
            } else if (n == -3) {
                // Control frame (ping/pong) — no app data, but the peer answered,
                // so the connection is bidirectionally alive. Reset RX liveness.
                last_rx_us = esp_timer_get_time();
                last_activity_us = last_rx_us;
            } else {
                break;  // n == -2: nothing more waiting
            }
        }
        if (error) break;
        if (did) {
            portENTER_CRITICAL(&s_stat_lock);
            s_stat.last_rx_us = static_cast<int64_t>(last_rx_us);
            portEXIT_CRITICAL(&s_stat_lock);
        }

        // TX: keep exactly one control message in flight across loop turns
        // (control_tx_step).
        if (!control_tx_step(tls, session, control_tx, session_generation,
                             heartbeat_sent, last_heartbeat_us,
                             svc_scratch, env_scratch, ws_buf,
                             &did, &last_activity_us)) {
            end_reason = "control send failed";
            error = true;
            break;
        }
        // A control message Link holds back while DMA-capable RAM is under its
        // reserve (the registration, a command's result) otherwise waits
        // silently, and a held registration leaves the device offline in
        // Muse: say so every 5 s while it does. The heap is only sampled
        // while something waits.
        {
            size_t dma_free = 0;
            bool held = (control_tx.json || uxQueueMessagesWaiting(s_result_q))
                        && (!noise_tx_has_dma_headroom(&dma_free)
                            || !noise_tx_has_contiguous_dma_headroom());
            int64_t now = esp_timer_get_time();
            if (!held) {
                dma_held_since_us = 0;
            } else if (!dma_held_since_us) {
                dma_held_since_us = now;
                dma_held_warned_us = now;
            } else if (now - dma_held_warned_us >= 5000000) {
                dma_held_warned_us = now;
                ESP_LOGW(TAG, "%s held for %d s: DMA-capable RAM is short (%u bytes free; sending needs %u)",
                         !control_tx.json ? "a command result"
                         : control_tx.is_registration ? "link.register"
                         : control_tx.is_heartbeat ? "link.heartbeat" : "a control message",
                         (int)((now - dma_held_since_us) / 1000000), (unsigned)dma_free,
                         (unsigned)NOISE_TX_DMA_RESERVE_BYTES);
            }
        }

        // A seal failure permanently poisons Noise. Check once per turn:
        // WS pings can still succeed and otherwise keep a dead session alive.
        if (!session.isEstablished()) {
            ESP_LOGW(TAG, "Noise session no longer established; reconnecting");
            end_reason = "Noise session broke";
            error = true;
            break;
        }

        // Keepalive: a WebSocket ping. The peer answers with a pong, so both
        // directions see traffic and middlebox idle timers (which drop the
        // idle server→device path otherwise) stay reset. This keeps the whole
        // WebSocket transport alive; Noise session health is checked above.
        // Ping when we've sent nothing for the interval, or when nothing has
        // come back for it even while we keep sending (pong proves the path).
        {
            const uint64_t now_us = esp_timer_get_time();
            const uint64_t interval_us = static_cast<uint64_t>(KEEPALIVE_INTERVAL_MS) * 1000;
            const uint64_t rx_idle_us = now_us - last_rx_us;
            if (rx_idle_us >= static_cast<uint64_t>(RX_IDLE_TIMEOUT_MS) * 1000) {
                ESP_LOGW(TAG, "nothing received for %llus; reconnecting",
                         (unsigned long long)(rx_idle_us / 1000000));
                end_reason = "no response from VM";
                error = true;
                break;
            }
            bool tx_idle = !did && now_us - last_activity_us >= interval_us;
            bool rx_idle = rx_idle_us >= interval_us && now_us - last_ws_ping_us >= interval_us;
            if (tx_idle || rx_idle) {
                if (!ws_send_ping(tls)) {
                    ESP_LOGW(TAG, "keepalive ping failed");
                    end_reason = "WebSocket ping failed";
                    error = true;
                    break;
                }
                ESP_LOGD(TAG, "keepalive ping sent");
                last_activity_us = last_ws_ping_us = now_us;
                did = true;
                portENTER_CRITICAL(&s_stat_lock);
                s_stat.last_ws_ping_us = static_cast<int64_t>(now_us);
                portEXIT_CRITICAL(&s_stat_lock);
            }
        }

        if (did) {
            last_busy_us = esp_timer_get_time();
        } else {
            idle_wait(tls, last_busy_us);
        }
    }

    s_connected = false;
    ESP_LOGI(TAG, "session ending (rx idle %llus at teardown)",
             (unsigned long long)((esp_timer_get_time() - last_rx_us) / 1000000));
    if (announced) {
        s_session_down_us = esp_timer_get_time();
        ESP_LOGI(TAG, "session down: %s after %us up, rx idle %us",
                 end_reason,
                 (unsigned)((s_session_down_us - session_up_us) / 1000000),
                 (unsigned)((s_session_down_us - last_rx_us) / 1000000));
        portENTER_CRITICAL(&s_stat_lock);
        s_stat.connected = false;
        s_stat.registered = false;
        portEXIT_CRITICAL(&s_stat_lock);
        stat_set_end(end_reason);
        notify_status("ws_disconnected");
    }
    // Clean exit (s_running went false) — no backoff needed.
    result = error ? closed_result : SESSION_OK;
    }  // end event loop scope

cleanup:
    clear_pending_json_body(control_tx);
    drop_held_control_message();
    free(ws_buf);
    free(rx_buf);
    free(svc_scratch);
    free(env_scratch);
    free(tf_scratch);
    free(sr_scratch);
    esp_tls_conn_destroy(tls);
    if (!session_up_us) note_attempt_failed(end_reason);
    return result;
}

static void noise_ctrl_task(void *arg) {
    (void)arg;
    uint32_t backoff = RECONNECT_MIN_MS;
    uint8_t short_failures = 0;
    while (s_running) {
        if (s_vm_id[0] == '\0') {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        uint64_t t0 = esp_timer_get_time();
        session_result_t result = run_session();
        uint64_t up_ms = (esp_timer_get_time() - t0) / 1000;
        if (update_reconnect_policy(result, up_ms, &backoff, &short_failures)) {
            notify_status("ws_refresh_needed");
        }
        if (result == SESSION_AUTH_FAILED) {
            notify_status("ws_auth_failed");
        }
        uint32_t wait_ms = jittered_ms(backoff);
        ESP_LOGI(TAG, "reconnect in %u ms (last session %llu ms)",
                 (unsigned)wait_ms, (unsigned long long)up_ms);
        reconnect_delay(wait_ms);
    }
    s_task = nullptr;
    // DeskBot: the task was made with xTaskCreatePinnedToCoreWithCaps (its
    // stack is in PSRAM), so it ends with vTaskDeleteWithCaps.
    vTaskDeleteWithCaps(nullptr);
}

// ---- Public API (extern "C") ------------------------------------------------

extern "C" void noise_ctrl_init(const char *node_id, const char *display_name,
                                noise_ctrl_status_cb on_status) {
    strncpy(s_node_id, node_id, sizeof(s_node_id) - 1);
    strncpy(s_display_name, display_name, sizeof(s_display_name) - 1);
    s_status_cb = on_status;
    s_connect_mutex = xSemaphoreCreateMutex();
    // DeskBot: the queue's storage in PSRAM (only tasks use it).
    s_result_q = xQueueCreateWithCaps(8, sizeof(pending_result), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

extern "C" void noise_ctrl_set_node_id(const char *node_id) {
    if (!node_id || !*node_id || strncmp(s_node_id, node_id, sizeof(s_node_id)) == 0) return;
    // Changes only when a setup commits (stores new credentials); a
    // registration then follows.
    snprintf(s_node_id, sizeof(s_node_id), "%s", node_id);
}

extern "C" bool noise_ctrl_get_host(char *out, size_t cap) {
    size_t len = strnlen(s_noise_host, sizeof(s_noise_host));
    if (!out || len >= cap) return false;
    memcpy(out, s_noise_host, len + 1);
    return true;
}

extern "C" void noise_ctrl_set_host(const char *host) {
    bool allowed = muse_server_noise_allowed(host);
    if (!allowed) ESP_LOGW(TAG, "Noise host not allowed in this build; using the default");
    snprintf(s_noise_host, sizeof(s_noise_host), "%s",
             allowed && host && *host ? host : NOISE_DEFAULT_HOST);
}

// The cached VM token, wiped before it's freed. Under s_connect_mutex.
static void drop_auth_token(void) {
    if (s_auth_token) device_key_wipe(s_auth_token, strlen(s_auth_token));
    free(s_auth_token);
    s_auth_token = nullptr;
}

extern "C" bool noise_ctrl_connect(const char *vm_id, const char *auth_token,
                                   const char *network_ssid) {
    if (!vm_id || !*vm_id || !auth_token || !*auth_token || !s_connect_mutex) {
        return false;
    }

    xSemaphoreTake(s_connect_mutex, portMAX_DELAY);

    if (s_task) {
        ESP_LOGI(TAG, "stopping existing session before reconnect");
        s_running = false;
        // Every wait in the session task is bounded: the TLS connect by its
        // timeout, the rest by s_running or a deadline.
        while (s_task) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }

    strncpy(s_vm_id, vm_id, sizeof(s_vm_id) - 1);
    s_vm_id[sizeof(s_vm_id) - 1] = '\0';
    store_wifi_ssid(network_ssid);
    drop_auth_token();
    s_auth_token = strdup(auth_token);
    portENTER_CRITICAL(&s_stat_lock);
    strlcpy(s_stat.vm_id, s_vm_id, sizeof(s_stat.vm_id));
    portEXIT_CRITICAL(&s_stat_lock);

    s_running = true;
    // DeskBot: the stack in PSRAM (the task never touches flash), on core 1
    // at priority 3: on core 0 at 5, TLS/Noise crypto starved DeskBot's main
    // loop, whose AXP2101 I2C read then timed out and aborted.
    if (!s_auth_token
        || xTaskCreatePinnedToCoreWithCaps(noise_ctrl_task, "noise_ctrl", NOISE_CTRL_STACK, nullptr,
                                           NOISE_CTRL_PRIORITY, &s_task, NOISE_CTRL_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_running = false;
        s_task = nullptr;
        ESP_LOGE(TAG, "failed to start noise control task");
        xSemaphoreGive(s_connect_mutex);
        return false;
    }

    xSemaphoreGive(s_connect_mutex);
    return true;
}

extern "C" bool noise_ctrl_reconnect(const char *network_ssid) {
    if (!s_connect_mutex) return false;
    char vm_id[sizeof(s_vm_id)];
    xSemaphoreTake(s_connect_mutex, portMAX_DELAY);
    strlcpy(vm_id, s_vm_id, sizeof(vm_id));
    char *token = s_auth_token ? strdup(s_auth_token) : nullptr;
    xSemaphoreGive(s_connect_mutex);
    bool ok = token && noise_ctrl_connect(vm_id, token, network_ssid);
    if (token) device_key_wipe(token, strlen(token));
    free(token);
    return ok;
}

// forget: the VM and token go too, so noise_ctrl_reconnect() has nothing to start.
static void end_session(bool forget) {
    if (!s_connect_mutex) return;
    xSemaphoreTake(s_connect_mutex, portMAX_DELAY);
    s_running = false;
    // Wait for the task to exit (bounded, see noise_ctrl_connect), then drain
    // any orphaned queue items so their request_id strings and cJSON trees
    // are freed.
    while (s_task != nullptr) {
        xSemaphoreGive(s_connect_mutex);
        vTaskDelay(pdMS_TO_TICKS(50));
        xSemaphoreTake(s_connect_mutex, portMAX_DELAY);
    }
    if (s_result_q) {
        pending_result stale;
        while (xQueueReceive(s_result_q, &stale, 0) == pdTRUE) {
            free(stale.request_id);
            cJSON_Delete(stale.result);
        }
    }
    if (forget) {
        s_vm_id[0] = '\0';
        drop_auth_token();
        portENTER_CRITICAL(&s_stat_lock);
        s_stat.vm_id[0] = '\0';
        portEXIT_CRITICAL(&s_stat_lock);
    }
    xSemaphoreGive(s_connect_mutex);
}

extern "C" void noise_ctrl_disconnect(void) {
    end_session(false);
}

extern "C" void noise_ctrl_forget(void) {
    end_session(true);
}

extern "C" bool noise_ctrl_is_connected(void) {
    return s_connected;
}

extern "C" bool noise_ctrl_is_running(void) {
    return s_task != nullptr;
}

// ---- DeskBot additions ------------------------------------------------------

extern "C" bool noise_ctrl_ping(void) {
    noise_ctrl_link_status_t st;
    noise_ctrl_link_status(&st);
    if (!st.connected || !st.registered) return false;
    s_ping_asked = true;
    return true;
}

extern "C" void noise_ctrl_link_status(noise_ctrl_link_status_t *out) {
    if (!out) return;
    portENTER_CRITICAL(&s_stat_lock);
    *out = s_stat;
    portEXIT_CRITICAL(&s_stat_lock);
    out->running = s_task != nullptr;
    out->connected = out->connected && s_connected;
}
