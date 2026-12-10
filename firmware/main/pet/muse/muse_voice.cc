// Muse's replies spoken with Gemini API TTS (see muse_voice.h).
//
// Flow: Speak() appends the text to a pending buffer and wakes the fetch task. The task
// takes everything pending, picks a model (TtsModelPolicy), POSTs a
// streamGenerateContent?alt=sse request (two with `split` on: the first sentence, then the
// rest) on its kept-alive connection and reads the stream as fast as it comes:
// SseAudioExtractor pulls the base64 audio out of each line and the PCM goes into a ring
// (PSRAM). The player task plays from the ring through a PlayoutGate (1.2 s prebuffer,
// 0.6 s rebuffer after an underrun), 60 ms per AudioService::PlayPcm, which blocks while
// xiaozhi's playback queue is full, so playback paces the player and nothing else.
//
// Connection: one esp_http_client handle on the fetch task, reused while the server keeps
// the connection (a response read to its end), checked before reuse (a kept socket that
// became readable was closed by the server) and retried once on a fresh one if a reused
// connection gets no response. Prepare() makes it ahead of the reply with a GET of the
// model's metadata without the key (a 4xx, no quota). Closed after kIdleCloseUs unused.
//
// Mouth: each 30 ms frame's MouthEnvelope level goes into a small ring as it is queued.
// The play clock (when the first chunk went out, re-synced after an underrun) says which
// frame is audible now; MouthLevel() reads that frame's level (atomics only).
#include "muse_voice.h"

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <netdb.h>
#include <nvs.h>
#include <sys/select.h>
#include <sys/socket.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "application.h"
#include "board.h"
#include "muse_store.h"
#include "tts_stream.h"

#define TAG "MuseVoice"

namespace pet::muse::voice {
namespace {

constexpr const char* kNs = "muse_voice";
constexpr const char* kHostName = "generativelanguage.googleapis.com";
constexpr const char* kHost = "https://generativelanguage.googleapis.com/v1beta/models/";
constexpr const char* kModels[TtsModelPolicy::kModels] = {"gemini-3.8-flash-tts", "gemini-3.8-flash-lite-tts"};
constexpr const char* kDefaultVoice = "Kore";

constexpr size_t kKeyMax = 128;
constexpr size_t kVoiceMax = 32;
constexpr size_t kStyleMax = 120;
constexpr size_t kPendingMax = 2048;  // queued reply text (PSRAM)
constexpr size_t kSpeakMax = 1500;    // text bytes per reply
constexpr size_t kSplitMin = 12;      // split: the first part has at least this much text

constexpr int kRate = 24000;                    // the stream's rate
constexpr size_t kChunk = kRate * 60 / 1000;    // 60 ms per PlayPcm
constexpr size_t kFrame = kRate * 30 / 1000;    // 30 ms per mouth level
// Tunables for a smooth start: speech begins once kPrebuffer is in (or the reply has all
// arrived); a ring that runs dry mid-stream pauses until kRebuffer is in again.
constexpr size_t kPrebuffer = kRate * 12 / 10;  // 1.2 s
constexpr size_t kRebuffer = kRate * 6 / 10;    // 0.6 s
constexpr size_t kRingSamples = kRate * 4;      // 4 s of decoded speech (PSRAM)
// Free samples needed before a read: one read can complete SSE lines worth this much
// (a read plus a part-filled line buffer, base64 -> PCM16).
constexpr size_t kReadRoom = 10240;
constexpr size_t kLineMax = 20 * 1024;          // longest SSE line seen ~10.7 KB
constexpr size_t kReadBuf = 8192;
constexpr size_t kErrBody = 2048;
constexpr int kConnectTimeoutMs = 15000;        // TLS, request, until the headers
constexpr int kStreamTimeoutMs = 300;           // per body read (a cancel is seen this soon)
constexpr int64_t kStallUs = 15 * 1000000LL;    // no bytes this long mid-stream: give up
constexpr int64_t kIdleCloseUs = 60 * 1000000LL;  // a kept connection unused this long: closed
constexpr int64_t kOutLatencyUs = 40000;        // PlayPcm to the speaker (I2S DMA)
constexpr int kEnvFrames = 64;

// ---- shared state ----

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
struct Config {
    bool enabled = true;
    bool split = false;
    char key[kKeyMax + 1] = "";
    char voice[kVoiceMax + 1] = "";
    char style[kStyleMax + 1] = "";
    bool rejected = false;  // a 4xx other than 429: off until a setting changes
};

// When things happened for the last reply, in ms after its text came (-1: not reached).
struct Timeline {
    int queued = -1, dns = -1, connected = -1, sent = -1, headers = -1, audio = -1, sound = -1;
    bool reused = false;      // the request went out on a kept connection
    int requests = 0;
    uint32_t rx_kb = 0;       // response bytes
    int rx_ms = 0;            // time spent streaming them
    float audio_s = 0;        // speech received
};

// The last pre-connect: its DNS and connect times (ms), the HTTP status, kept or not.
struct PreConnect {
    int dns = -1, connect = -1, http = 0;
    bool kept = false;
    uint32_t count = 0;
};

// Numbers for the console (fetch/player tasks write; benign tearing). Never text or key.
struct Stats {
    const char* phase = "idle";
    const char* model = "-";
    int http = 0;
    int latency_ms = -1;  // request to first audio
    char error[112] = "";
    uint64_t bytes_played = 0;
    uint32_t spoken = 0, skipped = 0;
    uint32_t underruns = 0, underruns_total = 0;
    float played_s = 0;   // the last reply's speech played
    uint32_t reused = 0, connects = 0;
    Timeline t;
    PreConnect pre;
};

// Everything bigger than a word lives in PSRAM (internal RAM is tight), made by Init().
struct Shared {
    Config cfg;                     // under g_lock
    char pending[kPendingMax + 1];  // queued text; under g_lock
    size_t pending_len = 0;
    int64_t pending_us = 0;         // when the first pending text came; under g_lock
    Stats stats;
    TtsModelPolicy policy;          // fetch task; StatusLine/Available read the cooldowns
    uint8_t env[kEnvFrames];        // mouth levels, player writes, pet task reads
};
Shared* g_s = nullptr;

std::atomic<bool> g_started{false};
std::atomic<uint32_t> g_gen{1};      // bumped by Cancel()
std::atomic<uint32_t> g_job_gen{0};  // the generation the fetch task works for
std::atomic<bool> g_active{false};   // a job runs
std::atomic<uint32_t> g_fail_gen{0}; // the generation whose speech failed or was refused
std::atomic<bool> g_prepare{false};
TaskHandle_t g_task = nullptr;
TaskHandle_t g_player = nullptr;
std::atomic<uint32_t> g_env_frames{0};
std::atomic<int64_t> g_play_t0{0};   // 0: nothing playing
std::atomic<uint32_t> g_play_gen{0}; // the generation the player plays for

int64_t NowUs() { return esp_timer_get_time(); }
int MsSince(int64_t t0) { return static_cast<int>((NowUs() - t0) / 1000); }

__attribute__((format(printf, 1, 2))) void SetError(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_s->stats.error, sizeof(g_s->stats.error), fmt, ap);
    va_end(ap);
}

// ---- NVS (internal-RAM stacks only) ----

std::string ReadNvs(const char* key) {
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return {};
    size_t len = 0;
    std::string out;
    if (nvs_get_str(h, key, nullptr, &len) == ESP_OK && len > 1) {
        out.resize(len);
        if (nvs_get_str(h, key, out.data(), &len) == ESP_OK) out.resize(len - 1);
        else out.clear();
    }
    nvs_close(h);
    return out;
}

bool WriteNvs(const char* key, const std::string& value) {
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = value.empty() ? nvs_erase_key(h, key) : nvs_set_str(h, key, value.c_str());
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

// AI Studio keys: the older AIza... form and the newer AQ.<...> form (dots allowed).
bool ValidKey(const std::string& k) {
    if (k.size() < 20 || k.size() > kKeyMax) return false;
    return std::all_of(k.begin(), k.end(),
                       [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'; });
}

bool ValidVoice(const std::string& v) {
    if (v.size() < 2 || v.size() > kVoiceMax) return false;
    return std::all_of(v.begin(), v.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)); });
}

bool ValidStyle(const std::string& s) {
    if (s.size() > kStyleMax) return false;
    return std::none_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

// The settings from NVS into g_s->cfg; a change re-enables speech after a rejection.
void LoadConfig() {
    std::string key = ReadNvs("key");
    if (!ValidKey(key)) key.clear();
    std::string name = ReadNvs("voice");
    if (!ValidVoice(name)) name = kDefaultVoice;
    std::string style = ReadNvs("style");
    if (!ValidStyle(style)) style.clear();
    bool enabled = ReadNvs("on") != "0";
    bool split = ReadNvs("split") == "1";
    if (!g_s) return;  // before Init(): it loads them
    portENTER_CRITICAL(&g_lock);
    g_s->cfg.enabled = enabled;
    g_s->cfg.split = split;
    strlcpy(g_s->cfg.key, key.c_str(), sizeof(g_s->cfg.key));
    strlcpy(g_s->cfg.voice, name.c_str(), sizeof(g_s->cfg.voice));
    strlcpy(g_s->cfg.style, style.c_str(), sizeof(g_s->cfg.style));
    g_s->cfg.rejected = false;
    portEXIT_CRITICAL(&g_lock);
    std::fill(key.begin(), key.end(), '\0');
}

bool Cancelled(uint32_t gen) { return gen != g_gen.load(); }

void MarkFailed(uint32_t gen) {
    if (!Cancelled(gen)) g_fail_gen = gen;
}

// ---- the job's buffers (PSRAM, for one job) ----

struct Work {
    char line[kLineMax];
    char read[kReadBuf];
    char err[kErrBody];
    int16_t ring[kRingSamples];
    int16_t chunk[kChunk];  // the player's
    char text[kPendingMax + 1];
    char key[kKeyMax + 1];
    char voice[kVoiceMax + 1];
    char style[kStyleMax + 2];
};

// The ring between the fetch task (writes at in) and the player (reads at out). Single
// producer, single consumer; positions in samples, monotonic within a job.
std::atomic<Work*> g_play_work{nullptr};
std::atomic<size_t> g_ring_in{0}, g_ring_out{0};
std::atomic<bool> g_feed_done{true};  // no more samples will come for this job
std::atomic<bool> g_play_done{true};  // the player is done with this job (heard, or cancelled)

size_t RingRoom() { return kRingSamples - (g_ring_in.load() - g_ring_out.load()); }

// The fetch side's writer: decoded bytes to samples (little-endian PCM16, verified,
// despite "audio/l16"), published after each Feed().
struct RingWriter {
    Work* w;
    size_t in;
    uint8_t carry = 0;  // an odd byte waiting for its pair
    bool has_carry = false;
    size_t dropped = 0;
    void Push(uint16_t v) {
        if (in - g_ring_out.load() >= kRingSamples) {
            ++dropped;
            return;
        }
        w->ring[in++ % kRingSamples] = static_cast<int16_t>(v);
    }
};

void OnAudio(void* ctx, const uint8_t* b, size_t n) {
    RingWriter& r = *static_cast<RingWriter*>(ctx);
    size_t i = 0;
    if (r.has_carry && n) {
        r.Push(static_cast<uint16_t>(r.carry | (b[0] << 8)));
        r.has_carry = false;
        i = 1;
    }
    for (; i + 1 < n; i += 2) r.Push(static_cast<uint16_t>(b[i] | (b[i + 1] << 8)));
    if (i < n) {
        r.carry = b[i];
        r.has_carry = true;
    }
}

// ---- the player task ----

struct Player {
    LinearResampler resampler;
    MouthEnvelope mouth;
    int out_rate = kRate;
    size_t played = 0;  // stream samples handed to PlayPcm
    int64_t t0 = 0;     // when sample 0 played (the play clock)
    bool ok = true;

    void Begin() {
        auto* codec = Board::GetInstance().GetAudioCodec();
        out_rate = codec && codec->output_sample_rate() > 0 ? codec->output_sample_rate() : kRate;
        resampler.Configure(kRate, out_rate);
        mouth.Reset();
        played = 0;
        t0 = 0;
        g_env_frames = 0;
    }

    // Plays n samples (blocks while xiaozhi's playback queue is full).
    void Play(const int16_t* pcm, size_t n) {
        int64_t now = NowUs();
        if (!t0) {
            t0 = now;
        } else if ((now - t0) * kRate / 1000000 > static_cast<int64_t>(played)) {
            t0 = now - static_cast<int64_t>(played) * 1000000 / kRate;  // ran dry: re-sync
        }
        for (size_t f = 0; f < n; f += kFrame) {
            float level = mouth.Feed(pcm + f, std::min(kFrame, n - f));
            uint32_t idx = g_env_frames.load();
            g_s->env[idx % kEnvFrames] = static_cast<uint8_t>(level * 255.0f);
            g_env_frames = idx + 1;
        }
        g_play_t0 = t0;
        std::vector<int16_t> out(resampler.MaxOut(n));
        out.resize(resampler.Process(pcm, n, out.data(), out.size()));
        ok = Application::GetInstance().GetAudioService().PlayPcm(std::move(out));
        played += n;
        g_s->stats.bytes_played += n * 2;
    }

    // Waits for the last of it to be heard.
    void Drain(uint32_t gen) {
        if (!t0) return;
        auto& audio = Application::GetInstance().GetAudioService();
        int64_t end = t0 + static_cast<int64_t>(played) * 1000000 / kRate + kOutLatencyUs;
        while (!Cancelled(gen)) {
            int64_t now = NowUs();
            if ((now >= end && audio.IsPlaybackIdle()) || now > end + 2000000) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
};

void PlayJob(Work& w, uint32_t gen, int64_t t_text) {
    Player p;
    p.Begin();
    PlayoutGate gate(kPrebuffer, kRebuffer, kChunk);
    size_t out = 0;
    while (!Cancelled(gen) && p.ok) {
        bool ended = g_feed_done.load();  // before `in`: once ended, `in` is final
        size_t avail = g_ring_in.load() - out;
        size_t n = gate.Next(avail, ended);
        if (n) {
            for (size_t i = 0; i < n; ++i) w.chunk[i] = w.ring[(out + i) % kRingSamples];
            out += n;
            g_ring_out = out;
            if (!p.t0) {
                g_s->stats.t.sound = MsSince(t_text);
                g_s->stats.phase = "playing";
            }
            p.Play(w.chunk, n);
        } else if (ended && !avail) {
            break;
        } else {
            if (gate.started()) g_s->stats.phase = "rebuffering";
            vTaskDelay(1);
        }
    }
    g_s->stats.phase = "finishing";
    p.Drain(gen);
    g_play_t0 = 0;
    g_s->stats.underruns = gate.underruns();
    g_s->stats.underruns_total += gate.underruns();
    g_s->stats.played_s = p.played / static_cast<float>(kRate);
}

std::atomic<int64_t> g_play_text_us{0};

void PlayerMain(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        Work* w = g_play_work.load();
        if (w) PlayJob(*w, g_play_gen.load(), g_play_text_us.load());
        g_play_done = true;
    }
}

// ---- the connection (fetch task only) ----

struct HttpTimes {
    int64_t connected_us = 0;
    int64_t headers_sent_us = 0;
};
HttpTimes g_http_times;

esp_err_t OnHttpEvent(esp_http_client_event_t* e) {
    if (e->event_id == HTTP_EVENT_ON_CONNECTED) g_http_times.connected_us = NowUs();
    else if (e->event_id == HTTP_EVENT_HEADERS_SENT) g_http_times.headers_sent_us = NowUs();
    return ESP_OK;
}

struct Conn {
    esp_http_client_handle_t h = nullptr;
    bool connected = false;  // a kept connection, ready for the next request
    int64_t last_used = 0;
};
Conn g_conn;

void ConnDrop() {
    if (!g_conn.h) return;
    esp_http_client_close(g_conn.h);
    esp_http_client_cleanup(g_conn.h);
    g_conn.h = nullptr;
    g_conn.connected = false;
}

// A kept connection the server has closed (or sent anything to, unasked) is dropped.
void ConnCheck() {
    if (!g_conn.h || !g_conn.connected) return;
    int fd = esp_http_client_get_socket(g_conn.h);
    bool stale = fd < 0 || NowUs() - g_conn.last_used > kIdleCloseUs;
    if (!stale) {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(fd, &rd);
        timeval tv = {0, 0};
        stale = select(fd + 1, &rd, nullptr, nullptr, &tv) != 0;
    }
    if (stale) {
        ESP_LOGI(TAG, "kept connection closed");
        ConnDrop();
    }
}

// Times the name lookup (lwIP caches it, so the connect after doesn't look again).
int TimeDns() {
    int64_t t = NowUs();
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    int rc = getaddrinfo(kHostName, "443", &hints, &res);
    if (res) freeaddrinfo(res);
    return rc == 0 ? MsSince(t) : -1;
}

struct SendTimes {
    int dns = -1;               // ms, a new connection only
    int64_t connected_us = 0;   // a new connection's TCP + TLS done
    int64_t sent_us = 0;        // the request (headers and body) written
    int64_t headers_us = 0;     // the response's headers in
    bool reused = false;
};

// Sends a request on the kept connection, or a new one; a kept connection that gets no
// response is replaced once. Returns the HTTP status (0: none).
int Send(const char* url, bool post, const std::string& body, const char* key, SendTimes* st) {
    ConnCheck();
    for (int attempt = 0; attempt < 2; ++attempt) {
        st->reused = g_conn.connected;
        if (!g_conn.h) {
            esp_http_client_config_t cfg = {};
            cfg.url = url;
            cfg.timeout_ms = kConnectTimeoutMs;
            cfg.buffer_size = static_cast<int>(kReadBuf);  // PSRAM (> the 1 KB internal threshold)
            cfg.buffer_size_tx = 1536;
            cfg.crt_bundle_attach = esp_crt_bundle_attach;
            cfg.disable_auto_redirect = true;
            cfg.keep_alive_enable = true;  // TCP keep-alive while the connection is kept
            cfg.event_handler = OnHttpEvent;
            g_conn.h = esp_http_client_init(&cfg);
            if (!g_conn.h) {
                SetError("no memory for the HTTP client");
                return 0;
            }
        } else {
            esp_http_client_set_url(g_conn.h, url);
            esp_http_client_set_timeout_ms(g_conn.h, kConnectTimeoutMs);
        }
        esp_http_client_handle_t c = g_conn.h;
        if (!st->reused) {
            st->dns = TimeDns();
            ++g_s->stats.connects;
        } else {
            ++g_s->stats.reused;
        }
        esp_http_client_set_method(c, post ? HTTP_METHOD_POST : HTTP_METHOD_GET);
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_header(c, "Accept", post ? "text/event-stream" : "application/json");
        if (key) esp_http_client_set_header(c, "x-goog-api-key", key);
        else esp_http_client_delete_header(c, "x-goog-api-key");
        g_http_times = {};
        int status = 0;
        esp_err_t err = esp_http_client_open(c, static_cast<int>(body.size()));
        g_conn.connected = false;  // until this response has been read to its end
        if (err == ESP_OK) {
            st->connected_us = g_http_times.connected_us;
            size_t sent = 0;
            while (sent < body.size()) {
                int n = esp_http_client_write(c, body.data() + sent, static_cast<int>(body.size() - sent));
                if (n <= 0) break;
                sent += static_cast<size_t>(n);
            }
            st->sent_us = NowUs();
            if (sent == body.size() && esp_http_client_fetch_headers(c) >= 0) {
                status = std::max(0, esp_http_client_get_status_code(c));
                st->headers_us = NowUs();
            }
        }
        if (status) return status;
        ConnDrop();
        if (!st->reused) {
            SetError("no response (%s)", err == ESP_OK ? "send or headers failed" : esp_err_to_name(err));
            return 0;
        }
        ESP_LOGI(TAG, "kept connection gave no response: reconnecting");
    }
    return 0;
}

// After a response read to its end: keep the connection if the server does.
void ConnDone() {
    if (!g_conn.h) return;
    g_conn.last_used = NowUs();
    g_conn.connected =
        esp_http_client_is_complete_data_received(g_conn.h) && esp_http_client_is_persistent_connection(g_conn.h);
    if (!g_conn.connected) ConnDrop();
}

// Reads a non-200 body to its end (the first cap - 1 bytes kept, NUL-terminated).
void ReadErrorBody(char* buf, size_t cap) {
    esp_http_client_handle_t c = g_conn.h;
    size_t len = 0;
    char sink[128];
    for (int i = 0; i < 64; ++i) {
        bool room = len + 1 < cap;
        int n = room ? esp_http_client_read(c, buf + len, static_cast<int>(cap - 1 - len))
                     : esp_http_client_read(c, sink, sizeof(sink));
        if (n <= 0) break;
        if (room) len += static_cast<size_t>(n);
    }
    buf[len] = '\0';
}

// Opens the connection ahead of a reply: a GET of the primary model's metadata without
// the key (a 4xx with a short body; nothing is generated, no quota is used).
void Warm() {
    ConnCheck();
    if (g_conn.connected) return;
    int64_t t = NowUs();
    std::string url = std::string(kHost) + kModels[0];
    SendTimes st;
    int status = Send(url.c_str(), false, std::string(), nullptr, &st);
    PreConnect& pre = g_s->stats.pre;
    pre.dns = st.dns;
    pre.connect = st.connected_us ? static_cast<int>((st.connected_us - t) / 1000) : -1;
    pre.http = status;
    ++pre.count;
    if (status) {
        char body[256];
        ReadErrorBody(body, sizeof(body));
        ConnDone();
    }
    pre.kept = g_conn.connected;
    ESP_LOGI(TAG, "pre-connect: dns %d ms, connected after %d ms, HTTP %d, %s (%d ms)", pre.dns, pre.connect,
             status, pre.kept ? "kept" : "not kept", MsSince(t));
}

// ---- the fetch task ----

// Streams a 200 response's audio into the ring. True when it all came (read to its end).
bool StreamAudio(Work& w, uint32_t gen, int64_t t_text, size_t* audio_bytes) {
    esp_http_client_handle_t c = g_conn.h;
    SseAudioExtractor sse(w.line, sizeof(w.line));
    RingWriter ring{&w, g_ring_in.load()};
    bool complete = false;
    int64_t t_start = NowUs(), last_data = t_start;
    uint32_t rx = 0;
    g_s->stats.phase = "fetching";
    esp_http_client_set_timeout_ms(c, kStreamTimeoutMs);
    while (!Cancelled(gen)) {
        if (RingRoom() < kReadRoom) {  // far ahead of the speaker: let TCP hold the rest
            last_data = NowUs();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        int n = esp_http_client_read(c, w.read, sizeof(w.read));
        if (n > 0) {
            last_data = NowUs();
            rx += static_cast<uint32_t>(n);
            size_t before = sse.audio_bytes();
            sse.Feed(w.read, n, OnAudio, &ring);
            g_ring_in = ring.in;
            if (before == 0 && sse.audio_bytes() > 0 && g_s->stats.t.audio < 0) {
                g_s->stats.t.audio = MsSince(t_text);  // the reply's first audio (not its second part's)
                g_s->stats.latency_ms = g_s->stats.t.audio;
            }
        } else if (n == -ESP_ERR_HTTP_EAGAIN) {
            if (NowUs() - last_data > kStallUs) {
                SetError("stream stalled");
                break;
            }
        } else {
            sse.Finish(OnAudio, &ring);
            g_ring_in = ring.in;
            complete = n == 0 && esp_http_client_is_complete_data_received(c);
            if (!complete) SetError("stream cut short");
            break;
        }
    }
    Timeline& tl = g_s->stats.t;
    tl.rx_kb += rx / 1024;
    tl.rx_ms += MsSince(t_start);
    tl.audio_s += sse.audio_bytes() / (2.0f * kRate);
    *audio_bytes = sse.audio_bytes();
    if (sse.saw_error()) {
        SetError("the stream reported an error");
        complete = false;
    }
    if (sse.overflows() || ring.dropped) {
        ESP_LOGW(TAG, "dropped audio: %u long lines, %u samples", (unsigned)sse.overflows(), (unsigned)ring.dropped);
    }
    if (complete && !Cancelled(gen)) ConnDone();
    else ConnDrop();  // not read to its end: the connection can't carry another request
    return complete && !Cancelled(gen);
}

enum class SegmentResult { kSpoken, kFailed, kCancelled };

// One request (model m) for one part of the reply. *retry_s gets a 429's retry hint.
int Request(int m, const std::string& body, Work& w, uint32_t gen, int64_t t_text, int* retry_s, bool* ok) {
    *retry_s = -1;
    *ok = false;
    std::string url = std::string(kHost) + kModels[m] + ":streamGenerateContent?alt=sse";
    SendTimes st;
    int status = Send(url.c_str(), true, body, w.key, &st);
    Timeline& tl = g_s->stats.t;
    if (!tl.requests++) {  // the timeline follows the reply's first request
        tl.reused = st.reused;
        auto rel = [t_text](int64_t us) { return us ? static_cast<int>((us - t_text) / 1000) : -1; };
        tl.dns = st.dns;
        tl.connected = st.reused ? -1 : rel(st.connected_us);
        tl.sent = rel(st.sent_us);
        tl.headers = rel(st.headers_us);
    }
    if (status == 200) {
        if (!Cancelled(gen)) {
            size_t bytes = 0;
            *ok = StreamAudio(w, gen, t_text, &bytes);
        } else {
            ConnDrop();
        }
    } else if (status) {
        ReadErrorBody(w.err, sizeof(w.err));
        ConnDone();
        std::string_view errbody(w.err);
        *retry_s = ParseRetryDelayS(errbody);
        std::string msg = ParseErrorMessage(errbody, 80);
        // Never echo the key, should an error ever quote it.
        for (size_t at; w.key[0] && (at = msg.find(w.key)) != std::string::npos;) msg.replace(at, strlen(w.key), "<key>");
        SetError("HTTP %d: %.80s", status, msg.empty() ? "no message" : msg.c_str());
    }
    return status;
}

// Speaks one part: one model, the other once on a 429.
SegmentResult Segment(const std::string& text, Work& w, uint32_t gen, int64_t t_text) {
    std::string body = BuildTtsRequest(text, w.style, w.voice);
    struct Wipe {  // the reply text doesn't linger in freed memory
        std::string& s;
        ~Wipe() { std::fill(s.begin(), s.end(), '\0'); }
    } wipe{body};
    unsigned tried = 0;
    for (int attempt = 0; attempt < TtsModelPolicy::kModels; ++attempt) {
        if (Cancelled(gen)) return SegmentResult::kCancelled;
        int m = g_s->policy.Pick(NowUs() / 1000, tried);
        if (m < 0) break;
        tried |= 1u << m;
        g_s->stats.model = kModels[m];
        g_s->stats.phase = "requesting";
        int retry_s = -1;
        bool ok = false;
        int status = Request(m, body, w, gen, t_text, &retry_s, &ok);
        g_s->stats.http = status;
        if (Cancelled(gen)) return SegmentResult::kCancelled;
        switch (ClassifyTtsStatus(status)) {
            case TtsOutcome::kOk:
                return ok ? SegmentResult::kSpoken : SegmentResult::kFailed;
            case TtsOutcome::kRateLimited:
                g_s->policy.OnRateLimited(m, NowUs() / 1000, retry_s);
                ESP_LOGW(TAG, "%s: rate limited (429), cooling down %d s", kModels[m],
                         static_cast<int>(g_s->policy.CooldownLeftMs(m, NowUs() / 1000) / 1000));
                continue;
            case TtsOutcome::kRejected:
                portENTER_CRITICAL(&g_lock);
                g_s->cfg.rejected = true;
                portEXIT_CRITICAL(&g_lock);
                ESP_LOGE(TAG, "speech off until a muse voice setting changes: %s", g_s->stats.error);
                return SegmentResult::kFailed;
            case TtsOutcome::kTransient:
                ESP_LOGW(TAG, "speech failed for this reply: %s", g_s->stats.error);
                return SegmentResult::kFailed;
        }
    }
    if (!tried) SetError("rate limited: both models cooling down");
    ESP_LOGW(TAG, "speech skipped (rate limited); the reply stays text only");
    return SegmentResult::kFailed;
}

// Speaks one batch of text (one request, or two with `split`), the player playing it as
// it comes.
void Job(Work& w, uint32_t gen, int64_t t_text) {
    portENTER_CRITICAL(&g_lock);
    memcpy(w.key, g_s->cfg.key, sizeof(w.key));
    memcpy(w.voice, g_s->cfg.voice, sizeof(w.voice));
    strlcpy(w.style, g_s->cfg.style, sizeof(w.style));
    bool enabled = g_s->cfg.enabled && !g_s->cfg.rejected && g_s->cfg.key[0];
    bool split = g_s->cfg.split;
    portEXIT_CRITICAL(&g_lock);
    if (!enabled) {
        MarkFailed(gen);
        return;
    }
    size_t sl = strlen(w.style);
    if (sl && w.style[sl - 1] != ' ') strlcat(w.style, " ", sizeof(w.style));
    std::string text = CleanSpeechText(w.text, kSpeakMax);
    if (text.empty()) {  // nothing speakable (symbols only): the captions show it
        MarkFailed(gen);
        return;
    }
    size_t cut = split ? SplitFirstSentence(text, kSplitMin) : 0;

    Stats& stats = g_s->stats;
    stats.t = Timeline();
    stats.t.queued = MsSince(t_text);
    stats.latency_ms = -1;
    stats.error[0] = '\0';
    stats.underruns = 0;
    stats.played_s = 0;

    // The player starts on this job's ring.
    bool player = g_player != nullptr;
    g_ring_in = 0;
    g_ring_out = 0;
    g_feed_done = false;
    g_play_done = !player;
    g_play_work = &w;
    g_play_gen = gen;
    g_play_text_us = t_text;
    if (player) xTaskNotifyGive(g_player);

    SegmentResult r = SegmentResult::kSpoken;
    if (cut) {
        r = Segment(text.substr(0, cut), w, gen, t_text);
        if (r == SegmentResult::kSpoken) r = Segment(text.substr(cut), w, gen, t_text);
    } else {
        r = Segment(text, w, gen, t_text);
    }
    std::fill(text.begin(), text.end(), '\0');
    g_feed_done = true;
    if (r != SegmentResult::kCancelled) stats.phase = "playing";
    while (!g_play_done.load()) vTaskDelay(pdMS_TO_TICKS(20));  // the player still reads w
    g_play_work = nullptr;

    if (r == SegmentResult::kSpoken) {
        ++stats.spoken;
    } else if (r == SegmentResult::kFailed) {
        ++stats.skipped;
        MarkFailed(gen);
    }
    ESP_LOGI(TAG,
             "played %.1f s of speech (%d request%s, first audio after %d ms, first sound after %d ms, "
             "underruns %u)%s",
             stats.played_s, stats.t.requests, stats.t.requests == 1 ? "" : "s", stats.t.audio, stats.t.sound,
             (unsigned)stats.underruns,
             r == SegmentResult::kCancelled ? ", stopped" : r == SegmentResult::kFailed ? ", incomplete" : "");
}

void TaskMain(void*) {
    for (;;) {
        // While a connection is kept, wake now and then to close it once it idles.
        ulTaskNotifyTake(pdTRUE, g_conn.h ? pdMS_TO_TICKS(5000) : portMAX_DELAY);
        for (;;) {
            portENTER_CRITICAL(&g_lock);
            bool any = g_s->pending_len > 0;
            portEXIT_CRITICAL(&g_lock);
            if (!any) break;
            // ~230 KB for this job only (line, ring, buffers), given back after it.
            Work* w = static_cast<Work*>(heap_caps_malloc(sizeof(Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            bool have = false;
            uint32_t gen = 0;
            int64_t t_text = 0;
            portENTER_CRITICAL(&g_lock);
            if (g_s->pending_len) {
                have = true;
                if (w) memcpy(w->text, g_s->pending, g_s->pending_len + 1);
                t_text = g_s->pending_us;
                g_s->pending_len = 0;
                g_s->pending[0] = '\0';
                gen = g_gen.load();
                g_job_gen = gen;
                g_active = true;
            }
            portEXIT_CRITICAL(&g_lock);
            if (!have) {
                heap_caps_free(w);
                break;
            }
            if (w) {
                Job(*w, gen, t_text);
                memset(w->key, 0, sizeof(w->key));
                memset(w->text, 0, sizeof(w->text));
                heap_caps_free(w);
            } else {
                ++g_s->stats.skipped;
                SetError("no memory (PSRAM) for speech");
                ESP_LOGE(TAG, "%s", g_s->stats.error);
                MarkFailed(gen);
            }
            g_play_t0 = 0;
            g_s->stats.phase = "idle";
            g_active = false;
        }
        if (g_prepare.exchange(false)) {
            g_s->stats.phase = "connecting";
            Warm();
            g_s->stats.phase = "idle";
        }
        if (g_conn.h && (!g_conn.connected || NowUs() - g_conn.last_used > kIdleCloseUs)) {
            if (g_conn.connected) ESP_LOGI(TAG, "idle: connection closed");
            ConnDrop();
        }
    }
}

}  // namespace

void Init() {
    if (g_started || g_s) return;
    void* mem = heap_caps_calloc(1, sizeof(Shared), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mem) {
        ESP_LOGE(TAG, "no memory for speech");
        return;
    }
    g_s = new (mem) Shared();
    LoadConfig();
    // PSRAM stacks: TLS and the stream, and the speaker feed (no NVS, no LVGL). Core 1:
    // the fetch task at 3, as the chat session (TLS work at most 3); the player at 4, as it
    // only copies and waits on the playback queue, and must never wait on the fetch.
    if (xTaskCreatePinnedToCoreWithCaps(PlayerMain, "muse_vplay", 4096, nullptr, 4, &g_player, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        g_player = nullptr;
        ESP_LOGE(TAG, "voice player task failed to start");
        return;
    }
    if (xTaskCreatePinnedToCoreWithCaps(TaskMain, "muse_voice", 16 * 1024, nullptr, 3, &g_task, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        g_task = nullptr;
        ESP_LOGE(TAG, "voice task failed to start");
        return;  // g_s stays: the settings still load and show
    }
    g_started = true;
    Settings st = GetSettings();
    ESP_LOGI(TAG, "speech %s, key %s, voice %s, split %s", st.enabled ? "on" : "off", st.has_key ? "set" : "none",
             st.voice.c_str(), st.split ? "on" : "off");
}

bool SetKey(const std::string& key) {
    if (!ValidKey(key)) {
        ESP_LOGW(TAG, "not an API key (%u chars)", (unsigned)key.size());
        return false;
    }
    bool ok = WriteNvs("key", key);
    LoadConfig();
    if (g_s) g_s->policy.Clear();  // another key may be another project, with its own quota
    ESP_LOGI(TAG, "API key %s: %s", ok ? "stored" : "NOT stored", Fingerprint(key).c_str());
    return ok;
}

bool ForgetKey() {
    bool ok = WriteNvs("key", "");
    LoadConfig();
    return ok;
}

std::string KeyFingerprint() {
    std::string key = ReadNvs("key");
    std::string fp = Fingerprint(ValidKey(key) ? key : std::string());
    std::fill(key.begin(), key.end(), '\0');
    return fp;
}

bool SetVoiceName(const std::string& name) {
    if (!ValidVoice(name)) return false;
    bool ok = WriteNvs("voice", name);
    LoadConfig();
    return ok;
}

bool SetStyle(const std::string& style) {
    if (!ValidStyle(style)) return false;
    bool ok = WriteNvs("style", style);
    LoadConfig();
    return ok;
}

bool SetEnabled(bool on) {
    bool ok = WriteNvs("on", on ? "1" : "0");
    LoadConfig();
    if (!on) Cancel();
    return ok;
}

bool SetSplit(bool on) {
    bool ok = WriteNvs("split", on ? "1" : "");
    LoadConfig();
    return ok;
}

Settings GetSettings() {
    Settings s;
    if (!g_s) return s;
    char voice[kVoiceMax + 1], style[kStyleMax + 1];
    portENTER_CRITICAL(&g_lock);
    s.enabled = g_s->cfg.enabled;
    s.split = g_s->cfg.split;
    s.has_key = g_s->cfg.key[0] != '\0';
    memcpy(voice, g_s->cfg.voice, sizeof(voice));
    memcpy(style, g_s->cfg.style, sizeof(style));
    portEXIT_CRITICAL(&g_lock);
    s.voice = voice;
    s.style = style;
    return s;
}

const char* SpeakResultName(SpeakResult r) {
    switch (r) {
        case SpeakResult::kQueued: return "queued";
        case SpeakResult::kOff: return "speech is off";
        case SpeakResult::kNoKey: return "no API key";
        case SpeakResult::kRejected: return "the API rejected the last request (see muse voice status)";
        case SpeakResult::kNotStarted: return "not started";
        case SpeakResult::kEmpty: return "nothing to say";
    }
    return "?";
}

SpeakResult Speak(const char* text, size_t len) {
    if (!g_started) return SpeakResult::kNotStarted;
    if (!text || !len) return SpeakResult::kEmpty;
    SpeakResult r = SpeakResult::kQueued;
    int64_t now = NowUs();
    portENTER_CRITICAL(&g_lock);
    if (!g_s->cfg.enabled) {
        r = SpeakResult::kOff;
    } else if (!g_s->cfg.key[0]) {
        r = SpeakResult::kNoKey;
    } else if (g_s->cfg.rejected) {
        r = SpeakResult::kRejected;
    } else {
        if (!g_s->pending_len) g_s->pending_us = now;
        if (g_s->pending_len && g_s->pending_len < kPendingMax) g_s->pending[g_s->pending_len++] = ' ';
        size_t take = std::min(len, kPendingMax - g_s->pending_len);
        memcpy(g_s->pending + g_s->pending_len, text, take);
        g_s->pending_len += take;
        g_s->pending[g_s->pending_len] = '\0';
    }
    if (r != SpeakResult::kQueued) g_fail_gen = g_gen.load();  // this reply stays text
    portEXIT_CRITICAL(&g_lock);
    if (r == SpeakResult::kQueued) {
        xTaskNotifyGive(g_task);
    } else {
        static std::atomic<int> last{-1};  // say why once, not per message
        if (last.exchange(static_cast<int>(r)) != static_cast<int>(r)) {
            ESP_LOGI(TAG, "reply not spoken: %s", SpeakResultName(r));
        }
    }
    return r;
}

void Cancel() {
    if (!g_s) return;
    portENTER_CRITICAL(&g_lock);
    g_s->pending_len = 0;
    g_s->pending[0] = '\0';
    g_gen.fetch_add(1);
    portEXIT_CRITICAL(&g_lock);
    g_play_t0 = 0;
}

bool Busy() {
    if (!g_s) return false;
    portENTER_CRITICAL(&g_lock);
    bool busy = g_s->pending_len > 0 || (g_active.load() && g_job_gen.load() == g_gen.load());
    portEXIT_CRITICAL(&g_lock);
    return busy;
}

bool Available() {
    if (!g_started || !g_s) return false;
    portENTER_CRITICAL(&g_lock);
    bool ok = g_s->cfg.enabled && g_s->cfg.key[0] && !g_s->cfg.rejected;
    portEXIT_CRITICAL(&g_lock);
    return ok && g_s->policy.Pick(NowUs() / 1000) >= 0;
}

void Prepare() {
    if (!Available()) return;
    g_prepare = true;
    xTaskNotifyGive(g_task);
}

bool Playing() { return g_play_t0.load() != 0 && g_play_gen.load() == g_gen.load(); }

bool Failed() { return g_fail_gen.load() == g_gen.load(); }

float MouthLevel() {
    int64_t t0 = g_play_t0.load();
    if (!t0 || !g_s) return 0;
    int64_t el = NowUs() - t0 - kOutLatencyUs;
    if (el < 0) return 0;
    uint64_t frame = static_cast<uint64_t>(el) * kRate / 1000000 / kFrame;
    uint32_t n = g_env_frames.load();
    if (frame >= n || n - frame > static_cast<uint32_t>(kEnvFrames)) return 0;
    return g_s->env[frame % kEnvFrames] / 255.0f;
}

std::string StatusLine() {
    if (!g_s) return "not started";
    Settings s = GetSettings();
    bool rejected;
    portENTER_CRITICAL(&g_lock);
    rejected = g_s->cfg.rejected;
    portEXIT_CRITICAL(&g_lock);
    int64_t now_ms = NowUs() / 1000;
    char cool[64] = "";
    for (int m = 0; m < TtsModelPolicy::kModels; ++m) {
        int64_t left = g_s->policy.CooldownLeftMs(m, now_ms);
        if (left > 0) {
            size_t at = strlen(cool);
            snprintf(cool + at, sizeof(cool) - at, "%s%s %ds", at ? ", " : "", m ? "lite" : "main",
                     static_cast<int>((left + 999) / 1000));
        }
    }
    const Stats& st = g_s->stats;
    char line[520];
    snprintf(line, sizeof(line),
             "%s%s, key %s, voice %s, style %s, split %s; %s; model %s, HTTP %d, first audio %d ms, "
             "cooldown %s; %u spoken, %u text only, %llu KB played; last reply %.1f s, underruns %u "
             "(total %u); prebuffer %d ms, rebuffer %d ms; last error: %s",
             !g_started ? "not started, " : "", s.enabled ? (rejected ? "on but stopped (rejected)" : "on") : "off",
             s.has_key ? "set" : "none", s.voice.c_str(), s.style.empty() ? "none" : "set", s.split ? "on" : "off",
             st.phase, st.model, st.http, st.latency_ms, cool[0] ? cool : "none", (unsigned)st.spoken,
             (unsigned)st.skipped, (unsigned long long)(st.bytes_played / 1024), st.played_s,
             (unsigned)st.underruns, (unsigned)st.underruns_total, static_cast<int>(kPrebuffer * 1000 / kRate),
             static_cast<int>(kRebuffer * 1000 / kRate), st.error[0] ? st.error : "none");
    return line;
}

std::string TimingLine() {
    if (!g_s) return "not started";
    const Stats& st = g_s->stats;
    const Timeline& t = st.t;
    float rate = t.rx_ms > 0 ? t.audio_s / (t.rx_ms / 1000.0f) : 0;  // x real time
    char line[420];
    snprintf(line, sizeof(line),
             "last reply (ms after its text; -1 not reached): queued %d, connected %d (%s, dns lookup %d ms), "
             "sent %d, headers %d, first audio %d, first sound %d; %d request%s, %u KB in %d ms (%.1f s of speech, "
             "%.1fx real time); connections %u new, %u reused; pre-connect #%u: dns lookup %d ms, connected in %d ms, "
             "HTTP %d, %s%s",
             t.queued, t.connected, t.reused ? "kept connection" : "new connection", t.dns, t.sent, t.headers,
             t.audio, t.sound, t.requests, t.requests == 1 ? "" : "s", (unsigned)t.rx_kb, t.rx_ms, t.audio_s, rate,
             (unsigned)st.connects, (unsigned)st.reused, (unsigned)st.pre.count, st.pre.dns, st.pre.connect,
             st.pre.http, st.pre.kept ? "kept" : "not kept", g_conn.connected ? "; a connection is open" : "");
    return line;
}

}  // namespace pet::muse::voice
