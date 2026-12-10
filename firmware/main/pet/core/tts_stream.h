// Cloud text-to-speech helpers (Gemini API TTS, streamed): pure logic, host-testable.
//
// The stream is server-sent events: one "data: {json}" line per chunk, each carrying
// candidates[0].content.parts[].inlineData.data, base64 of 24 kHz mono PCM16
// (little-endian, despite the "audio/l16" MIME type). SseAudioExtractor picks the audio
// out of those lines without parsing the whole JSON.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace pet {

// Decodes base64 (standard alphabet). Characters outside it are skipped (JSON escapes,
// line breaks); decoding stops at '='. `out` may be `in` itself (in-place): the output
// never overtakes the input. Returns the bytes written.
size_t Base64Decode(const char* in, size_t n, uint8_t* out);

// Splits an SSE byte stream into lines (in a caller-owned buffer, which should be in
// PSRAM: a line runs to ~11 KB) and hands on the decoded audio of each "data:" line's
// "data" values, in order. A line longer than the buffer is skipped (counted).
class SseAudioExtractor {
public:
    using AudioFn = void (*)(void* ctx, const uint8_t* bytes, size_t n);

    SseAudioExtractor(char* line_buf, size_t cap) : buf_(line_buf), cap_(cap) {}
    void Reset();
    // Takes the next bytes of the response body.
    void Feed(const char* data, size_t n, AudioFn fn, void* ctx);
    // The body ended: a last line without its newline is handled too.
    void Finish(AudioFn fn, void* ctx);

    size_t lines() const { return lines_; }          // "data:" lines seen
    size_t parts() const { return parts_; }          // audio parts decoded
    size_t audio_bytes() const { return bytes_; }
    size_t overflows() const { return overflows_; }  // lines too long for the buffer
    bool saw_error() const { return saw_error_; }    // a line carried an "error" object

private:
    void Line(AudioFn fn, void* ctx);

    char* buf_;
    size_t cap_;
    size_t len_ = 0;
    bool skipping_ = false;  // the current line overflowed: drop it up to its newline
    size_t lines_ = 0, parts_ = 0, bytes_ = 0, overflows_ = 0;
    bool saw_error_ = false;
};

// Speakable text: markdown marks (* _ # ` ~ >) dropped, line breaks and runs of spaces
// folded to one space, trimmed; at most max_bytes (cut at a UTF-8 boundary).
std::string CleanSpeechText(std::string_view text, size_t max_bytes);

// Appends s to out as the inside of a JSON string (quotes, backslashes and control
// characters escaped; UTF-8 passed through).
void AppendJsonEscaped(std::string& out, std::string_view s);

// The generateContent request body for TTS: the text (after an optional style prefix,
// e.g. "Say warmly: "), audio out, one prebuilt voice. No systemInstruction (TTS models
// reject it).
std::string BuildTtsRequest(std::string_view text, std::string_view style, std::string_view voice);

// An error body's retry hint ("retryDelay": "37s" in RESOURCE_EXHAUSTED details), rounded
// up to whole seconds; -1 when absent.
int ParseRetryDelayS(std::string_view body);
// An error body's "message" (first one), unescaped and cut to max_bytes; "" when absent.
std::string ParseErrorMessage(std::string_view body, size_t max_bytes);

// What an HTTP status means for speech. 0 is a network failure (no response).
enum class TtsOutcome : uint8_t {
    kOk,           // 200: audio follows
    kRateLimited,  // 429: this model's quota is used up for now
    kRejected,     // other 4xx (bad key, bad voice...): off until the settings change
    kTransient,    // 5xx, network: text only for this reply
};
TtsOutcome ClassifyTtsStatus(int http_status);

// Which model to ask, given 429 cooldowns. Models are tried in order (0 primary, 1 a
// lighter fallback with its own quota); a 429 cools a model down for its retry hint
// (default 60 s), so a busy minute never turns into a retry storm.
class TtsModelPolicy {
public:
    static constexpr int kModels = 2;
    static constexpr int kDefaultCooldownS = 60;
    static constexpr int kMaxCooldownS = 24 * 3600;

    // The first model not in `tried` (bit per model) and not cooling down; -1 when none.
    int Pick(int64_t now_ms, unsigned tried = 0) const;
    void OnRateLimited(int model, int64_t now_ms, int retry_s);
    int64_t CooldownLeftMs(int model, int64_t now_ms) const;
    void Clear();

private:
    int64_t until_ms_[kModels] = {};
};

// When to play buffered speech (a jitter buffer's gate). Playback starts once `prebuffer`
// samples are in, or the stream has ended; then it plays `chunk` at a time. Should the
// buffer run short while the stream is still open (an underrun), it pauses until
// `rebuffer` samples are in again (or the end) instead of feeding scraps.
class PlayoutGate {
public:
    PlayoutGate(size_t prebuffer, size_t rebuffer, size_t chunk)
        : prebuffer_(prebuffer), rebuffer_(rebuffer), chunk_(chunk) {}
    void Reset();
    // How many samples to play now (0: wait). `avail`: samples buffered; `ended`: no more
    // will come. Returns 0 with ended and nothing buffered: all played.
    size_t Next(size_t avail, bool ended);
    bool started() const { return started_; }
    bool buffering() const { return buffering_; }
    uint32_t underruns() const { return underruns_; }

private:
    size_t prebuffer_, rebuffer_, chunk_;
    bool started_ = false;
    bool buffering_ = true;
    uint32_t underruns_ = 0;
};

// Where to split speakable text so its start can be synthesized on its own: the end of
// the first sentence (after its spaces) that ends at or past min_bytes, when more text
// follows; 0 when it is one sentence (or nothing worth a second request follows). A
// sentence ends at . ! ? or an ellipsis (or CJK 。！？) followed by a space (closing quotes
// and brackets may come between). Not after an abbreviation ("Mr.", "e.g.", "etc."), an
// initial ("J."), or inside a number ("3.5").
size_t SplitFirstSentence(std::string_view text, size_t min_bytes);

// Mouth openness from speech: RMS per frame (~30 ms), gated, normalised to a slowly
// decaying peak, fast to open and a little slower to close. 0..1.
class MouthEnvelope {
public:
    void Reset();
    float Feed(const int16_t* pcm, size_t samples);
    float level() const { return level_; }

private:
    float level_ = 0;
    float peak_ = 0;
};

// Streaming linear resampler (mono PCM16), for a codec not at the stream's rate.
class LinearResampler {
public:
    void Configure(int in_rate, int out_rate);
    void Reset();
    // Resamples the next `n` input samples into out (at most cap); returns samples written.
    size_t Process(const int16_t* in, size_t n, int16_t* out, size_t cap);
    // Output samples for n input samples (an upper bound, for sizing).
    size_t MaxOut(size_t n) const;

private:
    int in_rate_ = 1, out_rate_ = 1;
    double pos_ = 0;   // the next output's position, in input samples from this chunk's start
    int16_t prev_ = 0;  // the last sample of the previous chunk (position -1)
};

}  // namespace pet
