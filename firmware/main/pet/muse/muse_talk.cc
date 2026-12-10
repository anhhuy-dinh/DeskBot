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
 * Modified for DeskBot: esp32/main/voice.c's Wi-Fi voice turn (wifi_turn, record,
 * reply), rewritten in C++ for the pet: an energy endpoint (core/voice_endpoint)
 * instead of the button release, a tap to end or cancel, reply text paged on screen
 * and logged (spoken by DeskBot's muse_voice, not the SDK's TTS path), state
 * polled by the pet task through atomics.
 */
// A voice turn with Muse from the pet (see muse_talk.h). Modelled on the SDK's
// esp32/main/voice.c (wifi_turn / record / reply): begin, stream the mic, end, then
// drain the reply's events and its (silent) speech until the turn is done.
#include "muse_talk.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>

#include "application.h"
#include "muse_glue.h"
#include "muse_voice.h"
#include "voice_endpoint.h"

#define TAG "MuseTalk"

namespace pet::muse::talk {
namespace {

constexpr int kRate = 16000;
constexpr int kFrame = 320;                 // 20 ms
constexpr int kWarmupFrames = 6;            // ~120 ms after the codec opens: dropped
// A note ended by a tap is sent from 0.5 s of recorded audio; a shorter one is a cancel.
// The pet's tap window (ListeningMs) counts on the same clock: from the first frame sent.
constexpr size_t kMinTapNote = kRate / 2;
constexpr int64_t kTurnTimeoutUs = 180 * 1000000LL;
constexpr int64_t kSpeechWaitUs = 150 * 1000000LL;  // the spoken reply, after its captions
constexpr size_t kReplyLogMax = 4096;
constexpr size_t kTextMax = 192;

// Shared with the pet task (under g_lock).
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
char g_text[kTextMax];
std::atomic<int> g_state{static_cast<int>(State::kIdle)};
std::atomic<uint32_t> g_version{0};
std::atomic<bool> g_busy{false};
std::atomic<bool> g_stop{false};
std::atomic<bool> g_cancel{false};
std::atomic<bool> g_hush{false};  // no speech for the rest of this turn
std::atomic<int64_t> g_listen_us{0};
TaskHandle_t g_task = nullptr;

// Numbers about the last turn, for the console (never its words).
struct Stats {
    float note_s = 0, speech_s = 0;
    int floor = 0, peak = 0;
    const char* end = "-";
    int reply_chars = 0;
    float reply_s = 0;
};
Stats g_stats;  // talk task writes; the console reads (benign tearing)

// The talk task's buffers, in PSRAM (its stack is in PSRAM too).
struct Work {
    int16_t pcm[kFrame];
    char event[96];
    char caption[kTextMax];
    char last_line[96];
    char reply[kReplyLogMax];  // the whole reply, for the log
    size_t reply_len;
};
Work* g_work = nullptr;

int64_t NowUs() { return esp_timer_get_time(); }

void SetState(State s, const char* text = nullptr) {
    portENTER_CRITICAL(&g_lock);
    strlcpy(g_text, text ? text : "", sizeof(g_text));
    portEXIT_CRITICAL(&g_lock);
    g_state = static_cast<int>(s);
    g_version.fetch_add(1);
}

// The session's reasons come in capitals ("DIDN'T CATCH THAT"): sentence case for the bubble.
void Fail(const char* why) {
    char text[kTextMax];
    strlcpy(text, why && why[0] ? why : "Something went wrong", sizeof(text));
    bool upper = true;
    for (const char* p = text; *p; ++p) {
        if (islower(static_cast<unsigned char>(*p))) upper = false;
    }
    if (upper) {
        for (char* p = text + 1; *p; ++p) *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
    }
    ESP_LOGW(TAG, "turn failed: %s", text);
    SetState(State::kError, text);
}

// Adds a caption page to the reply log. Pages overlap by a line (muse_glue.h), so a
// page's first line is skipped when it is the line the last page ended with.
void AppendReply(const char* page) {
    Work& w = *g_work;
    const char* p = page;
    bool first = true;
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? static_cast<size_t>(nl - p) : strlen(p);
        bool repeat = first && len == strlen(w.last_line) && strncmp(p, w.last_line, len) == 0;
        if (!repeat && len) {
            if (w.reply_len && w.reply_len + 1 < kReplyLogMax) w.reply[w.reply_len++] = ' ';
            size_t take = std::min(len, kReplyLogMax - 1 - w.reply_len);
            memcpy(w.reply + w.reply_len, p, take);
            w.reply_len += take;
            w.reply[w.reply_len] = '\0';
        }
        size_t keep = std::min(len, sizeof(w.last_line) - 1);
        memcpy(w.last_line, p, keep);
        w.last_line[keep] = '\0';
        first = false;
        p += len;
        if (*p == '\n') ++p;
    }
}

enum class NoteEnd { kSpeechEnded, kMaxLength, kNoSpeech, kTap, kCancelled, kMicFailed };

const char* NoteEndName(NoteEnd e) {
    switch (e) {
        case NoteEnd::kSpeechEnded: return "silence";
        case NoteEnd::kMaxLength: return "max length";
        case NoteEnd::kNoSpeech: return "no speech";
        case NoteEnd::kTap: return "tap";
        case NoteEnd::kCancelled: return "cancelled";
        case NoteEnd::kMicFailed: return "mic failed";
    }
    return "?";
}

// Streams the mic into the note until the endpoint, a tap or a cancel. *samples gets
// the samples sent.
NoteEnd Record(size_t* samples) {
    auto& audio = Application::GetInstance().GetAudioService();
    std::vector<int16_t> mic;  // ReadMicPcm's buffers are > 1 KB: they land in PSRAM
    VoiceEndpoint ep;
    NoteEnd end = NoteEnd::kMicFailed;
    int errors = 0, warmup = kWarmupFrames;
    *samples = 0;
    for (;;) {
        if (g_cancel) {
            end = NoteEnd::kCancelled;
            break;
        }
        if (g_stop) {
            end = NoteEnd::kTap;
            break;
        }
        if (!audio.ReadMicPcm(mic, kFrame)) {
            if (++errors > 25) break;  // ~0.25 s+ of failures: no mic (xiaozhi has it?)
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        errors = 0;
        if (warmup > 0) {
            --warmup;
            continue;
        }
        if (mic.empty()) continue;
        VoiceAudio(mic.data(), mic.size());
        if (*samples == 0) g_listen_us = NowUs();  // the note starts with its first frame
        *samples += mic.size();
        VoiceEndpointResult r = ep.Feed(mic.data(), mic.size());
        if (r == VoiceEndpointResult::SpeechEnded) end = NoteEnd::kSpeechEnded;
        else if (r == VoiceEndpointResult::MaxLength) end = NoteEnd::kMaxLength;
        else if (r == VoiceEndpointResult::NoSpeech) end = NoteEnd::kNoSpeech;
        else continue;
        break;
    }
    g_stats.note_s = static_cast<float>(*samples) / kRate;
    g_stats.speech_s = ep.speech_ms() / 1000.0f;
    g_stats.floor = static_cast<int>(ep.noise_floor());
    g_stats.peak = static_cast<int>(ep.peak_rms());
    g_stats.end = NoteEndName(end);
    ESP_LOGI(TAG, "note: %.1f s (speech %.1f s), ended by %s; levels floor %d peak %d", g_stats.note_s,
             g_stats.speech_s, g_stats.end, g_stats.floor, g_stats.peak);
    return end;
}

// Waits for the spoken reply (muse_voice), which runs behind the captions: it starts
// about 3 s after the text. False when the turn was cancelled meanwhile.
bool WaitForSpeech() {
    int64_t start = NowUs();
    while (voice::Busy()) {
        if (g_cancel || g_hush) {
            voice::Cancel();
            if (g_cancel) return false;
            break;
        }
        if (NowUs() - start > kSpeechWaitUs) {
            ESP_LOGW(TAG, "speech still going after %d s: stopped", static_cast<int>(kSpeechWaitUs / 1000000));
            voice::Cancel();
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return true;
}

// Drains the reply: its events, and its "speech" (silence that paces the captions; the
// spoken reply plays on the side, muse_voice) read in real time so each caption page stays
// up for its reading time.
void Reply() {
    Work& w = *g_work;
    w.reply_len = 0;
    w.reply[0] = '\0';
    w.last_line[0] = '\0';
    char incomplete[64] = "";
    bool done = false;
    size_t played = 0;
    int64_t t0 = NowUs(), play_t0 = 0;
    for (;;) {
        if (g_cancel) {
            VoiceCancel();
            ESP_LOGI(TAG, "reply cancelled");
            SetState(State::kIdle);
            return;
        }
        int64_t now = NowUs();
        if (now - t0 > kTurnTimeoutUs) {
            VoiceCancel();
            Fail("Muse took too long");
            return;
        }
        VoiceEv ev;
        while ((ev = VoiceEvent(w.event, sizeof(w.event))) != VoiceEv::kNone) {
            switch (ev) {
                case VoiceEv::kSent:
                case VoiceEv::kHeard:  // the transcript: never logged or shown
                    if (static_cast<State>(g_state.load()) == State::kSending) SetState(State::kThinking);
                    break;
                case VoiceEv::kReply:
                    break;  // the caption below has it
                case VoiceEv::kDone:
                    done = true;
                    strlcpy(incomplete, w.event, sizeof(incomplete));
                    break;
                case VoiceEv::kError:
                    Fail(w.event);
                    return;
                default:
                    break;
            }
        }
        // Real-time pacing: read no further than the time since the speech began.
        size_t want = kFrame;
        if (play_t0) {
            int64_t due = (now - play_t0) * kRate / 1000000 - static_cast<int64_t>(played);
            want = due <= 0 ? 0 : static_cast<size_t>(std::min<int64_t>(due, kFrame));
        }
        size_t n = want ? VoiceRead(w.pcm, want, done ? 0 : 20) : 0;
        if (n) {
            if (!play_t0) play_t0 = now;
            played += n;
        } else if (done && want) {
            break;  // all of it read
        } else if (want && play_t0) {
            // The stream ran dry (the session paces each message once it is finished):
            // restart the clock at what was played, or the wait for the next message
            // becomes debt that rushes its first caption pages past.
            play_t0 = NowUs() - static_cast<int64_t>(played) * 1000000 / kRate;
        }
        if (VoiceCaption(played, w.caption, sizeof(w.caption)) && w.caption[0]) {
            char shown[kTextMax];
            portENTER_CRITICAL(&g_lock);
            memcpy(shown, g_text, sizeof(shown));
            portEXIT_CRITICAL(&g_lock);
            if (static_cast<State>(g_state.load()) != State::kReplying || strcmp(shown, w.caption) != 0) {
                AppendReply(w.caption);
                SetState(State::kReplying, w.caption);
            }
        }
        if (g_hush && voice::Busy()) voice::Cancel();  // later messages stay unspoken too
        if (!want) vTaskDelay(pdMS_TO_TICKS(20));
    }
    g_stats.reply_chars = static_cast<int>(w.reply_len);
    g_stats.reply_s = (NowUs() - t0) / 1e6f;
    if (w.reply_len) ESP_LOGI(TAG, "reply (%.1f s): %s", g_stats.reply_s, w.reply);
    if (!WaitForSpeech()) {
        ESP_LOGI(TAG, "reply cancelled while speaking");
        SetState(State::kIdle);
        return;
    }
    if (incomplete[0]) {
        Fail(incomplete);
        return;
    }
    if (!w.reply_len) {
        Fail("No reply");
        return;
    }
    SetState(State::kIdle);
}

void RunTurn() {
    SetState(State::kListening);
    // The mic would hear the tap's (or anything else's) sound effect: let it finish.
    auto& audio = Application::GetInstance().GetAudioService();
    vTaskDelay(pdMS_TO_TICKS(60));
    for (int i = 0; i < 40 && !audio.IsPlaybackIdle(); ++i) vTaskDelay(pdMS_TO_TICKS(20));
    if (g_cancel) {
        SetState(State::kIdle);
        return;
    }
    if (!VoiceBegin()) {
        Fail("Muse isn't connected");
        return;
    }
    size_t samples = 0;
    NoteEnd end = Record(&samples);
    g_listen_us = 0;
    // The mic's job is done: power its input down now, not 15 s later.
    audio.ReleaseMic();
    switch (end) {
        case NoteEnd::kCancelled:
            VoiceCancel();
            SetState(State::kIdle);
            return;
        case NoteEnd::kMicFailed:
            VoiceCancel();
            Fail("Microphone unavailable");
            return;
        case NoteEnd::kNoSpeech:
            VoiceCancel();
            Fail("I didn't hear anything");
            return;
        case NoteEnd::kTap:
            if (samples < kMinTapNote) {  // a tap before 0.5 s of audio cancels
                ESP_LOGI(TAG, "note under 0.5 s ended by a tap: cancelled");
                VoiceCancel();
                SetState(State::kIdle);
                return;
            }
            break;
        default:
            break;
    }
    VoiceEnd();
    SetState(State::kSending);
    // While Muse thinks, open the speech connection (DNS, TLS) so the reply's audio can
    // start as soon as its text comes. Not while recording: the handshake's CPU on core 1
    // would starve the mic.
    voice::Prepare();
    Reply();
}

void TaskMain(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        RunTurn();
        g_busy = false;
    }
}

bool EnsureTask() {
    if (g_task) return true;
    if (!g_work) {
        g_work = static_cast<Work*>(heap_caps_calloc(1, sizeof(Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!g_work) return false;
    }
    // Stack in PSRAM: nothing here touches flash (no NVS); I2S/I2C reads and the
    // session's queues are fine there. Core 1 at 2, below the chat session (3).
    if (xTaskCreatePinnedToCoreWithCaps(TaskMain, "muse_talk", 6144, nullptr, 2, &g_task, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        g_task = nullptr;
        ESP_LOGE(TAG, "talk task failed to start");
        return false;
    }
    return true;
}

}  // namespace

const char* StateName(State s) {
    switch (s) {
        case State::kIdle: return "idle";
        case State::kListening: return "listening";
        case State::kSending: return "sending";
        case State::kThinking: return "thinking";
        case State::kReplying: return "replying";
        case State::kError: return "error";
    }
    return "?";
}

StartResult Start() {
    if (!ChatReady()) return StartResult::kNotReady;
    if (g_busy.exchange(true)) return StartResult::kBusy;
    if (!EnsureTask()) {
        g_busy = false;
        return StartResult::kNoTask;
    }
    g_stop = false;
    g_cancel = false;
    g_hush = false;
    voice::Cancel();  // whatever still speaks (`muse voice say`, the last turn's tail)
    xTaskNotifyGive(g_task);
    return StartResult::kStarted;
}

void Stop() {
    if (g_busy) g_stop = true;
}

void Cancel() {
    if (g_busy) g_cancel = true;
    voice::Cancel();
}

void Hush() {
    if (g_busy) g_hush = true;
    voice::Cancel();
}

State GetState(uint32_t* version) {
    if (version) *version = g_version.load();
    return static_cast<State>(g_state.load());
}

std::string Text() {
    char text[kTextMax];
    portENTER_CRITICAL(&g_lock);
    memcpy(text, g_text, sizeof(text));
    portEXIT_CRITICAL(&g_lock);
    text[sizeof(text) - 1] = '\0';
    return text;
}

uint32_t ListeningMs() {
    int64_t t = g_listen_us.load();
    return t ? static_cast<uint32_t>((NowUs() - t) / 1000) : 0;
}

bool Busy() { return g_busy.load(); }

std::string StatusLine() {
    char line[200];
    const Stats& s = g_stats;
    snprintf(line, sizeof(line),
             "%s; last note %.1f s (speech %.1f s, ended by %s, floor %d, peak %d), reply %d chars in %.1f s",
             StateName(GetState()), s.note_s, s.speech_s, s.end, s.floor, s.peak, s.reply_chars, s.reply_s);
    return line;
}

}  // namespace pet::muse::talk
