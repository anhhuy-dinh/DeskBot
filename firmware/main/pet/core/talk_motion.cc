#include "talk_motion.h"

#include <algorithm>
#include <cmath>

namespace pet {
namespace {

constexpr float kTwoPi = 6.2831853f;
constexpr float kRockHz = 0.45f;       // one gentle sway every ~2 s
constexpr float kRest = 0.01f;         // below this a move is zero
constexpr float kPhraseS = 0.9f;       // speech this long before a pause may blink
constexpr float kBlinkGapS = 1.8f;     // at most one talk blink this often
constexpr float kPauseS = 0.22f;       // quiet this long ends a phrase

float Approach(float cur, float target, float rate, float dt) {
    float k = 1.0f - std::exp(-rate * dt);
    return cur + (target - cur) * k;
}

}  // namespace

void TalkMotion::Reset() { *this = TalkMotion(); }

TalkPose TalkMotion::Update(float dt, float level) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    level = std::clamp(level, 0.0f, 1.0f);
    // Quick to rise with a syllable, a little slower to settle.
    syll_ = Approach(syll_, level, level > syll_ ? 18.0f : 10.0f, dt);
    energy_ = Approach(energy_, level > 0.05f ? 1.0f : 0.0f, level > 0.05f ? 3.0f : 1.6f, dt);
    if (syll_ < kRest && level == 0.0f) syll_ = 0;
    if (energy_ < kRest && level == 0.0f) energy_ = 0;
    if (energy_ > 0) phase_ = std::fmod(phase_ + kTwoPi * kRockHz * dt, kTwoPi);
    else phase_ = 0;

    TalkPose p;
    p.lift = kLiftPx * syll_;
    p.stretch = kStretch * syll_;
    p.rock = kRockPx * energy_ * std::sin(phase_);

    since_blink_s_ += dt;
    if (level > 0.05f) {
        voiced_s_ += dt + quiet_s_;  // a short gap is part of the phrase
        quiet_s_ = 0;
    } else if (voiced_s_ > 0 && (quiet_s_ += dt) >= kPauseS) {
        // A pause: after a phrase, blink (not after every gap between words).
        if (voiced_s_ >= kPhraseS && since_blink_s_ >= kBlinkGapS) {
            p.blink = true;
            since_blink_s_ = 0;
        }
        voiced_s_ = 0;
        quiet_s_ = 0;
    }
    return p;
}

}  // namespace pet
