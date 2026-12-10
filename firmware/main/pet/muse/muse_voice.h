// Muse's replies spoken aloud (DeskBot's own code, not the Muse SDK's): Google Gemini API
// TTS, streamed as 24 kHz mono PCM16 over HTTPS (server-sent events), played through
// AudioService::PlayPcm at the speaker's volume (the pet's UI-sound switch doesn't mute it).
//
// One request per reply message (the free tier allows 3 a minute per model): on a 429 the
// lighter model is tried once, then the reply stays text only and each model cools down for
// its retry hint. A rejected request (bad key, bad voice) turns speech off until a setting
// changes; a server or network failure skips only that reply.
//
// Two tasks (PSRAM stacks, core 1), neither touching NVS or LVGL: the fetch task (priority
// 3, like the chat session) does the HTTPS stream into a PCM ring; the player (priority 4,
// little work) feeds the speaker from the ring, so a slow read never starves the speaker.
// Playback starts once 1.2 s is buffered (or the reply has all arrived) and pauses to
// build up 0.6 s again should the ring ever run dry (an underrun, counted). The HTTPS
// connection is kept open between requests (closed after a minute idle) and can be made
// ahead of time (Prepare(), while Muse thinks), so the TLS handshake is off the reply's
// path. The settings live in RAM, loaded by Init() and the setters (both on tasks with
// internal-RAM stacks). The pet reads MouthLevel() / Playing() and draws the face itself.
//
// Privacy: only Muse's reply text goes to Google (never the user's audio or words). Nothing
// here logs the text or the key (the key shows as a fingerprint only).
#pragma once

#include <cstddef>
#include <string>

namespace pet::muse::voice {

// Loads the settings from NVS and starts the task. Internal-RAM stack; once.
void Init();

// ---- settings (NVS namespace "muse_voice"; internal-RAM stack) ----
// A Gemini API key from aistudio.google.com. Never printed: see KeyFingerprint().
bool SetKey(const std::string& key);
bool ForgetKey();
std::string KeyFingerprint();  // "39 chars, sha256 ...", or "none"
// A prebuilt voice name ("Kore", "Puck", ...).
bool SetVoiceName(const std::string& name);
// Words put before the text, as direction ("Say warmly: "); "" for none (the default).
bool SetStyle(const std::string& style);
bool SetEnabled(bool on);
// Splits a reply's first sentence into its own request, fetched first, so speech starts
// sooner on long replies; the rest is fetched while it plays. Two requests per reply (the
// free tier's 3 a minute per model then lasts 1-2 replies). Off by default.
bool SetSplit(bool on);
struct Settings {
    bool enabled = true;
    bool split = false;
    bool has_key = false;
    std::string voice;
    std::string style;
};
Settings GetSettings();

// ---- speaking (any task; never blocks, never reads flash) ----
enum class SpeakResult { kQueued, kOff, kNoKey, kRejected, kNotStarted, kEmpty };
const char* SpeakResultName(SpeakResult r);
// Queues text to speak after what is already queued (texts queued while one plays go
// out together, in one request).
SpeakResult Speak(const char* text, size_t len);
// Drops what is queued and stops what plays (a new turn, a tap).
void Cancel();
// Queued, being fetched or playing.
bool Busy();
// Would a reply be spoken now: speech on, a key, not rejected, a model not cooling down.
bool Available();
// Opens the HTTPS connection ahead of a reply (a talk turn's note was sent), when speech is
// available and no connection is open; returns at once.
void Prepare();
// Speech is audible now (the first chunk went out; through any pause to rebuffer).
bool Playing();
// Since the last Cancel(), a text was refused (off, no key, rejected) or its speech failed
// (rate limited, network, cut short): the reply is, at least partly, text only.
bool Failed();
// The mouth's openness for the speech playing now, 0..1 (0 when silent).
float MouthLevel();
// One line for the console: settings, model, last latency, HTTP code, error, cooldowns,
// bytes played, underruns. Never the key or any text.
std::string StatusLine();
// The last reply's timeline (ms after its text came: queued, DNS, connected, request sent,
// headers, first audio, first sound), the stream's rate, and the last pre-connect.
std::string TimingLine();

}  // namespace pet::muse::voice
