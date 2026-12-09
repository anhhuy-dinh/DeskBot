#include "sfx.h"

#include <algorithm>
#include <cmath>

namespace pet {
namespace {

constexpr float kTwoPi = 6.2831853f;

enum class Wave : uint8_t { Sine, Triangle, Square, Buzz, Noise };

// One note: frequency glides from f0 to f1 (exponentially), with optional vibrato.
struct Seg {
    float ms;
    float f0, f1;
    Wave wave = Wave::Sine;
    float vol = 1.0f;
    float vib_hz = 0, vib_depth = 0;  // vibrato depth as a fraction of the frequency
    float trem_hz = 0;                // tremolo (amplitude wobble), full depth
};

constexpr Seg Rest(float ms) { return Seg{ms, 0, 0, Wave::Sine, 0}; }

class Synth {
public:
    Synth(int rate, uint32_t seed) : rate_(rate), rng_(seed * 2654435761u + 12345u) {}

    void Add(const Seg& s, float pitch = 1.0f) {
        int n = static_cast<int>(s.ms * rate_ / 1000.0f);
        int attack = std::min(n / 4, rate_ * 4 / 1000);    // 4 ms
        int release = std::min(n / 3, rate_ * 18 / 1000);  // 18 ms
        for (int i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / std::max(1, n - 1);
            float sec = static_cast<float>(i) / rate_;
            float v = 0.0f;
            if (s.vol > 0.0f) {
                float f = s.f0 * std::pow(s.f1 / s.f0, t) * pitch;
                if (s.vib_hz > 0) f *= 1.0f + s.vib_depth * std::sin(kTwoPi * s.vib_hz * sec);
                phase_ += f / rate_;
                phase_ -= std::floor(phase_);
                v = Osc(s.wave, phase_);
                float env = 1.0f;
                if (i < attack) env = static_cast<float>(i) / attack;
                if (i > n - release) env = std::min(env, static_cast<float>(n - i) / release);
                if (s.trem_hz > 0) env *= 0.55f + 0.45f * std::sin(kTwoPi * s.trem_hz * sec);
                v *= env * s.vol;
            }
            out_.push_back(static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * kAmp));
        }
    }
    std::vector<int16_t> Take() { return std::move(out_); }
    float Rand() {  // 0..1
        rng_ = rng_ * 1664525u + 1013904223u;
        return static_cast<float>((rng_ >> 8) & 0xFFFF) / 65535.0f;
    }

private:
    static constexpr float kAmp = 11000.0f;

    float Osc(Wave w, float p) {
        switch (w) {
            case Wave::Sine: return std::sin(kTwoPi * p);
            case Wave::Triangle: return 4.0f * std::fabs(p - 0.5f) - 1.0f;
            case Wave::Square: return (p < 0.5f ? 0.6f : -0.6f);
            case Wave::Buzz: return (p < 0.3f ? 0.6f : -0.6f) * 0.7f + (Rand() - 0.5f) * 0.6f;
            case Wave::Noise: return (Rand() - 0.5f) * 1.4f;
        }
        return 0.0f;
    }

    int rate_;
    uint32_t rng_;
    float phase_ = 0.0f;
    std::vector<int16_t> out_;
};

}  // namespace

std::vector<int16_t> SynthesizeSfx(Sound s, int rate, uint32_t seed) {
    if (s == Sound::None || rate <= 0) return {};
    Synth syn(rate, seed);
    float p = 0.94f + syn.Rand() * 0.12f;  // +-6 % pitch variety
    switch (s) {
        case Sound::None:
            break;
        case Sound::Pop:  // quick bubbly blip
            syn.Add({45, 700, 1700, Wave::Sine}, p);
            break;
        case Sound::Happy:  // rising arpeggio
            for (float f : {660.0f, 830.0f, 990.0f, 1320.0f}) syn.Add({70, f, f, Wave::Triangle, 0.8f}, p);
            break;
        case Sound::Alert:  // "uh-oh"
            syn.Add({140, 560, 540, Wave::Triangle}, p);
            syn.Add(Rest(40));
            syn.Add({230, 420, 380, Wave::Triangle}, p);
            break;
        case Sound::Dizzy:
        case Sound::Wobble:  // woozy warble, falling
            syn.Add({650, 900, 380, Wave::Sine, 0.9f, 13, 0.18f}, p);
            break;
        case Sound::Sad:  // "wah wah wahhh"
            syn.Add({230, 440, 420, Wave::Triangle, 0.8f}, p);
            syn.Add({230, 415, 395, Wave::Triangle, 0.8f}, p);
            syn.Add({520, 392, 300, Wave::Triangle, 0.8f, 6, 0.04f}, p);
            break;
        case Sound::Boing:  // spring
            syn.Add({380, 140, 520, Wave::Sine, 1.0f, 22, 0.25f}, p);
            break;
        case Sound::Giggle:  // "hee-hee-hee"
            for (int i = 0; i < 5; ++i) {
                float f = (i % 2 ? 1250.0f : 1450.0f) - i * 40.0f;
                syn.Add({55, f, f * 1.15f, Wave::Triangle, 0.7f, 30, 0.05f}, p);
                syn.Add(Rest(35));
            }
            break;
        case Sound::SlideUp:  // slide whistle up
            syn.Add({420, 320, 1600, Wave::Sine, 0.9f, 5, 0.02f}, p);
            break;
        case Sound::SlideDown:  // slide whistle down (falling)
            syn.Add({520, 1600, 300, Wave::Sine, 0.9f, 5, 0.02f}, p);
            break;
        case Sound::Raspberry:  // "pbbbbt"
            syn.Add({480, 95, 80, Wave::Buzz, 0.9f, 0, 0, 28}, p);
            break;
        case Sound::Chirp:  // little bird tweet
            syn.Add({35, 2100, 2900, Wave::Sine, 0.6f}, p);
            syn.Add(Rest(45));
            syn.Add({40, 2300, 3200, Wave::Sine, 0.6f}, p);
            break;
        case Sound::Yawn:  // big sleepy yawn
            syn.Add({250, 380, 520, Wave::Triangle, 0.6f}, p);
            syn.Add({650, 520, 230, Wave::Triangle, 0.7f, 5, 0.03f}, p);
            break;
        case Sound::Bonk:  // head bonk
            syn.Add({25, 1, 1, Wave::Noise, 0.6f});
            syn.Add({150, 260, 90, Wave::Sine, 1.0f}, p);
            break;
        case Sound::Alarm:  // cheerful wake-up ditty, repeated by the caller
            for (float f : {1047.0f, 1319.0f, 1568.0f, 2093.0f}) {
                syn.Add({90, f, f, Wave::Square, 0.8f});
                syn.Add(Rest(30));
            }
            syn.Add({90, 1568, 1568, Wave::Square, 0.8f});
            syn.Add(Rest(30));
            syn.Add({260, 2093, 2093, Wave::Square, 0.8f, 7, 0.01f});
            syn.Add(Rest(250));
            break;
        case Sound::Sparkle:  // twinkly bells
            for (float f : {1760.0f, 2093.0f, 2637.0f, 3136.0f}) syn.Add({55, f, f, Wave::Triangle, 0.45f}, p);
            break;
    }
    return syn.Take();
}

}  // namespace pet
