#include "mood.h"

#include <algorithm>

namespace pet {
namespace {
Reaction R(Expression e, uint32_t hold, Sound s) { return Reaction{true, e, hold, s}; }

template <size_t N>
Reaction Pick(const Reaction (&options)[N], uint32_t& variant) {
    return options[variant++ % N];
}
}  // namespace

void Mood::AddHappiness(float d) { happiness_ = std::clamp(happiness_ + d, 0.0f, 1.0f); }

Reaction Mood::OnStimulus(Stimulus s, uint32_t now) {
    bool was_asleep = Asleep(now);
    Touch(now);
    switch (s) {
        case Stimulus::Tap: {
            if (was_asleep) return R(Expression::Surprised, 1200, Sound::Boing);
            if (now - tap_window_start_ > 4000) {
                tap_window_start_ = now;
                taps_in_window_ = 0;
            }
            if (++taps_in_window_ >= 6) {
                taps_in_window_ = 0;
                AddHappiness(-0.1f);
                return R(Expression::Annoyed, 1800, Sound::Raspberry);
            }
            AddHappiness(0.02f);
            static const Reaction kTap[] = {
                R(Expression::Happy, 900, Sound::Pop),   R(Expression::Laugh, 1300, Sound::Giggle),
                R(Expression::Happy, 900, Sound::Chirp), R(Expression::Wink, 1100, Sound::Pop),
                R(Expression::Surprised, 900, Sound::Boing),
            };
            return Pick(kTap, variant_);
        }
        case Stimulus::Pet: {
            AddHappiness(0.12f);
            if (happiness_ > 0.8f) {
                static const Reaction kLoved[] = {
                    R(Expression::Love, 2200, Sound::Happy),
                    R(Expression::HeartEyes, 2400, Sound::Sparkle),
                    R(Expression::Shy, 2200, Sound::Giggle),
                };
                return Pick(kLoved, variant_);
            }
            static const Reaction kPet[] = {
                R(Expression::Happy, 2200, Sound::Happy),
                R(Expression::Shy, 2000, Sound::Chirp),
            };
            return Pick(kPet, variant_);
        }
        case Stimulus::LongPress:
            AddHappiness(0.08f);
            return R(Expression::HeartEyes, 2500, Sound::Sparkle);
        case Stimulus::Shake:
            if (now - shake_window_start_ > 20000) {
                shake_window_start_ = now;
                shakes_in_window_ = 0;
            }
            AddHappiness(-0.12f);
            if (++shakes_in_window_ >= 3) {
                shakes_in_window_ = 0;
                return R(Expression::Angry, 3000, Sound::Raspberry);
            }
            return R(Expression::Vortex, 2800, Sound::Wobble);
        case Stimulus::Knock: {
            if (was_asleep) return R(Expression::Surprised, 1500, Sound::Bonk);
            static const Reaction kKnock[] = {
                R(Expression::Surprised, 1400, Sound::Bonk),
                R(Expression::Confused, 1400, Sound::Boing),
                R(Expression::Suspicious, 1600, Sound::Pop),
            };
            return Pick(kKnock, variant_);
        }
        case Stimulus::PickedUp:
            return R(Expression::Surprised, 1300, Sound::SlideUp);
        case Stimulus::PutDown:
            return R(Expression::Happy, 1000, Sound::None);
        case Stimulus::UpsideDown:
            upside_down_ = true;
            return R(Expression::Scared, 60000, Sound::Alert);
        case Stimulus::Upright:
            upside_down_ = false;
            return R(Expression::Dizzy, 1500, Sound::Wobble);
        case Stimulus::FreeFall:
            AddHappiness(-0.1f);
            return R(Expression::KnockedOut, 2500, Sound::SlideDown);
        case Stimulus::ChargingStarted:
            AddHappiness(0.1f);
            return R(Expression::Starstruck, 2000, Sound::Sparkle);
        case Stimulus::ButtonPoke:
            return R(Expression::Wink, 1500, Sound::Pop);
        case Stimulus::GameBotWon: {
            AddHappiness(0.1f);
            static const Reaction kWon[] = {
                R(Expression::Laugh, 2500, Sound::Giggle),
                R(Expression::Smug, 2500, Sound::Happy),
            };
            return Pick(kWon, variant_);
        }
        case Stimulus::GameBotLost: {
            static const Reaction kLost[] = {
                R(Expression::Cry, 2800, Sound::Sad),
                R(Expression::Sad, 2500, Sound::Sad),
            };
            return Pick(kLost, variant_);
        }
        case Stimulus::GameDraw:
            AddHappiness(0.05f);
            return R(Expression::Mischief, 1500, Sound::Pop);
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

bool IsNightHour(int hour, int start, int end) {
    if (start == end) return false;
    if (start < end) return hour >= start && hour < end;
    return hour >= start || hour < end;
}

uint32_t Mood::CycleIdle(uint32_t now) const {
    uint32_t idle = idle_ms(now);
    if (cfg_.nap_ms == 0 || !naps_allowed_) return idle;
    return idle % (cfg_.sleep_ms + cfg_.nap_ms);
}

bool Mood::Asleep(uint32_t now) const { return CycleIdle(now) >= cfg_.sleep_ms; }

Expression Mood::BaseExpression(uint32_t now) const {
    if (upside_down_) return Expression::Scared;
    uint32_t idle = CycleIdle(now);
    if (idle >= cfg_.sleep_ms) return Expression::Asleep;
    if (idle >= cfg_.sleepy_ms || battery_low_) return Expression::Sleepy;
    if (idle >= cfg_.bored_ms) return Expression::Bored;
    if (happiness_ > 0.75f) return Expression::Happy;
    if (happiness_ < 0.3f) return Expression::Sad;
    return Expression::Neutral;
}

}  // namespace pet
