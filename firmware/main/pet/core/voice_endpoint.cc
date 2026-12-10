#include "voice_endpoint.h"

#include <algorithm>
#include <cmath>

namespace pet {

void VoiceEndpoint::Reset() { *this = VoiceEndpoint(cfg_); }

float VoiceEndpoint::Rms(const int16_t* pcm, size_t n) {
    if (n == 0) return 0;
    double sum = 0;
    for (size_t i = 0; i < n; ++i) sum += static_cast<double>(pcm[i]) * pcm[i];
    return static_cast<float>(std::sqrt(sum / static_cast<double>(n)));
}

uint32_t VoiceEndpoint::ToMs(uint64_t samples) const {
    int rate = cfg_.sample_rate > 0 ? cfg_.sample_rate : 16000;
    return static_cast<uint32_t>(samples * 1000 / static_cast<uint64_t>(rate));
}

uint32_t VoiceEndpoint::elapsed_ms() const { return ToMs(total_); }
uint32_t VoiceEndpoint::speech_ms() const { return ToMs(voiced_); }

VoiceEndpointResult VoiceEndpoint::Feed(const int16_t* pcm, size_t n) {
    if (result_ != VoiceEndpointResult::Continue || n == 0) return result_;
    float rms = Rms(pcm, n);
    last_rms_ = rms;
    peak_rms_ = std::max(peak_rms_, rms);
    total_ += n;
    if (!have_floor_) {  // the first frame sets the floor (the note starts before the voice)
        have_floor_ = true;
        floor_ = std::max(cfg_.floor_min, rms);
    }

    // Decide against the floor as it was, then let this frame move it.
    if (!speech_started_) {
        bool loud = rms > std::max(cfg_.start_ratio * floor_, cfg_.start_level);
        loud_ = loud ? loud_ + n : 0;
        if (ToMs(loud_) >= cfg_.min_speech_ms) {
            speech_started_ = true;
            voiced_ = loud_;
            quiet_ = 0;
        }
    } else {
        bool voiced = rms > std::max(cfg_.stop_ratio * floor_, cfg_.stop_level);
        if (voiced) {
            voiced_ += n;
            quiet_ = 0;
        } else {
            quiet_ += n;
        }
    }

    if (rms < floor_) {
        floor_ = std::max(cfg_.floor_min, rms);
    } else if (cfg_.floor_double_ms > 0) {
        float rise = std::exp2(static_cast<float>(ToMs(n)) / static_cast<float>(cfg_.floor_double_ms));
        floor_ = std::min(rms, floor_ * rise);
    }

    if (speech_started_ && ToMs(quiet_) >= cfg_.silence_end_ms) {
        result_ = VoiceEndpointResult::SpeechEnded;
    } else if (elapsed_ms() >= cfg_.max_ms) {
        result_ = VoiceEndpointResult::MaxLength;
    } else if (!speech_started_ && elapsed_ms() >= cfg_.no_speech_ms) {
        result_ = VoiceEndpointResult::NoSpeech;
    }
    return result_;
}

}  // namespace pet
