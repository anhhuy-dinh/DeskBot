// End-of-speech detection for a spoken note: a small energy VAD over 16 kHz mono PCM16.
// Pure logic (host-testable). Feed it the mic frames as they come (any length; 10-30 ms
// is typical); it tracks the room's noise floor and says when the note is over.
#pragma once

#include <cstddef>
#include <cstdint>

namespace pet {

struct VoiceEndpointConfig {
    int sample_rate = 16000;
    uint32_t silence_end_ms = 1200;  // quiet this long after speech ends the note
    uint32_t max_ms = 20000;         // hard cap on the note
    uint32_t no_speech_ms = 6000;    // give up when no speech has started by then
    uint32_t min_speech_ms = 100;    // loud this long (in a row) counts as speech
    // A frame is loud when its RMS is above both start_ratio x the noise floor and
    // start_level; once speaking, it stays voiced above stop_ratio x floor and stop_level.
    float start_ratio = 3.0f;  // ~ +9.5 dB
    float stop_ratio = 2.0f;   // ~ +6 dB
    float start_level = 300.0f;
    float stop_level = 200.0f;
    // The floor drops at once to a quieter frame and rises by doubling every floor_double_ms
    // while frames are louder (minimum tracking: the gaps between words pull it back down).
    uint32_t floor_double_ms = 2000;
    float floor_min = 20.0f;
};

enum class VoiceEndpointResult : uint8_t {
    Continue,     // keep listening
    SpeechEnded,  // speech, then silence_end_ms of quiet
    MaxLength,    // max_ms reached
    NoSpeech,     // no speech within no_speech_ms
};

class VoiceEndpoint {
public:
    explicit VoiceEndpoint(const VoiceEndpointConfig& config = {}) : cfg_(config) {}
    void Reset();
    // Takes the next frame; returns the decision after it. A final result latches.
    VoiceEndpointResult Feed(const int16_t* pcm, size_t samples);

    bool speech_started() const { return speech_started_; }
    float noise_floor() const { return floor_; }
    float last_rms() const { return last_rms_; }
    float peak_rms() const { return peak_rms_; }
    uint32_t elapsed_ms() const;
    uint32_t speech_ms() const;  // voiced time since speech started

private:
    static float Rms(const int16_t* pcm, size_t samples);
    uint32_t ToMs(uint64_t samples) const;

    VoiceEndpointConfig cfg_;
    VoiceEndpointResult result_ = VoiceEndpointResult::Continue;
    bool have_floor_ = false;
    bool speech_started_ = false;
    float floor_ = 0;
    float last_rms_ = 0;
    float peak_rms_ = 0;
    uint64_t total_ = 0;   // samples fed
    uint64_t loud_ = 0;    // loud samples in a row (before speech starts)
    uint64_t quiet_ = 0;   // unvoiced samples in a row (after speech starts)
    uint64_t voiced_ = 0;  // voiced samples since speech started
};

}  // namespace pet
