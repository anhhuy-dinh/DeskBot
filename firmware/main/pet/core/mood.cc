#include "mood.h"

#include <algorithm>

namespace pet {
namespace {
Reaction R(Expression e, uint32_t hold, Sound s) { return Reaction{true, e, hold, s}; }
}  // namespace

void Mood::AddHappiness(float d) { happiness_ = std::clamp(happiness_ + d, 0.0f, 1.0f); }

Reaction Mood::OnStimulus(Stimulus s, uint32_t now) {
    bool was_asleep = Asleep(now);
    Touch(now);
    switch (s) {
        case Stimulus::Tap:
            if (was_asleep) return R(Expression::Surprised, 1200, Sound::Pop);
            if (now - tap_window_start_ > 4000) {
                tap_window_start_ = now;
                taps_in_window_ = 0;
            }
            if (++taps_in_window_ >= 6) {
                taps_in_window_ = 0;
                AddHappiness(-0.1f);
                return R(Expression::Angry, 1800, Sound::Alert);
            }
            AddHappiness(0.02f);
            return R(Expression::Happy, 900, Sound::Pop);
        case Stimulus::Pet:
            AddHappiness(0.12f);
            return R(happiness_ > 0.8f ? Expression::Love : Expression::Happy, 2200, Sound::Happy);
        case Stimulus::LongPress:
            AddHappiness(0.08f);
            return R(Expression::Love, 2500, Sound::Happy);
        case Stimulus::Shake:
            if (now - shake_window_start_ > 20000) {
                shake_window_start_ = now;
                shakes_in_window_ = 0;
            }
            AddHappiness(-0.12f);
            if (++shakes_in_window_ >= 3) {
                shakes_in_window_ = 0;
                return R(Expression::Angry, 3000, Sound::Alert);
            }
            return R(Expression::Dizzy, 2500, Sound::Dizzy);
        case Stimulus::Knock:
            if (was_asleep) return R(Expression::Surprised, 1500, Sound::Pop);
            knock_toggle_ ^= 1;
            return R(knock_toggle_ ? Expression::Confused : Expression::Surprised, 1400, Sound::Pop);
        case Stimulus::PickedUp:
            return R(Expression::Surprised, 1300, Sound::Pop);
        case Stimulus::PutDown:
            return R(Expression::Happy, 1000, Sound::None);
        case Stimulus::UpsideDown:
            upside_down_ = true;
            return R(Expression::Scared, 60000, Sound::Alert);
        case Stimulus::Upright:
            upside_down_ = false;
            return R(Expression::Dizzy, 1500, Sound::None);
        case Stimulus::FreeFall:
            AddHappiness(-0.1f);
            return R(Expression::Scared, 2500, Sound::Alert);
        case Stimulus::ChargingStarted:
            AddHappiness(0.1f);
            return R(Expression::Joy, 2000, Sound::Happy);
        case Stimulus::ButtonPoke:
            return R(Expression::Wink, 1500, Sound::Pop);
        case Stimulus::GameBotWon:
            AddHappiness(0.1f);
            return R(Expression::Joy, 2500, Sound::Happy);
        case Stimulus::GameBotLost:
            return R(Expression::Sad, 2500, Sound::Sad);
        case Stimulus::GameDraw:
            AddHappiness(0.05f);
            return R(Expression::Happy, 1500, Sound::Pop);
    }
    return Reaction{};
}

void Mood::Tick(uint32_t now) {
    if (last_tick_ms_ == 0) last_tick_ms_ = now;
    float minutes = (now - last_tick_ms_) / 60000.0f;
    last_tick_ms_ = now;
    // Drift slowly back to a content baseline.
    float target = 0.55f;
    float step = 0.02f * minutes;
    if (happiness_ > target) happiness_ = std::max(target, happiness_ - step);
    else happiness_ = std::min(target, happiness_ + step);
}

bool Mood::Asleep(uint32_t now) const { return idle_ms(now) >= cfg_.sleep_ms; }

Expression Mood::BaseExpression(uint32_t now) const {
    if (upside_down_) return Expression::Scared;
    uint32_t idle = idle_ms(now);
    if (idle >= cfg_.sleep_ms) return Expression::Asleep;
    if (idle >= cfg_.sleepy_ms || battery_low_) return Expression::Sleepy;
    if (idle >= cfg_.bored_ms) return Expression::Bored;
    if (happiness_ > 0.75f) return Expression::Happy;
    if (happiness_ < 0.3f) return Expression::Sad;
    return Expression::Neutral;
}

}  // namespace pet
