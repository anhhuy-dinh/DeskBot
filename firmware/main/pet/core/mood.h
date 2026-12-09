// The pet's mood: turns stimuli into reactions and decides the resting expression
// (happy/sad/bored/sleepy/asleep). Pure logic (host-testable); time is passed in.
#pragma once

#include <cstdint>

#include "expressions.h"

namespace pet {

enum class Stimulus : uint8_t {
    Tap,
    Pet,
    LongPress,
    Shake,
    Knock,
    PickedUp,
    PutDown,
    UpsideDown,
    Upright,
    FreeFall,
    ChargingStarted,
    ButtonPoke,
    GameBotWon,
    GameBotLost,
    GameDraw,
};

enum class Sound : uint8_t {
    None, Pop, Happy, Alert, Dizzy, Sad,
    Boing, Giggle, SlideUp, SlideDown, Raspberry, Chirp, Wobble, Yawn, Bonk, Sparkle, Alarm,
};

struct Reaction {
    bool valid = false;
    Expression expr = Expression::Neutral;
    uint32_t hold_ms = 0;
    Sound sound = Sound::None;
};

struct MoodConfig {
    uint32_t bored_ms = 60 * 1000;
    uint32_t sleepy_ms = 120 * 1000;
    uint32_t sleep_ms = 180 * 1000;
};

class Mood {
public:
    explicit Mood(MoodConfig cfg = {}) : cfg_(cfg) {}

    void SetConfig(const MoodConfig& cfg) { cfg_ = cfg; }
    Reaction OnStimulus(Stimulus s, uint32_t now_ms);
    // Call about once per second.
    void Tick(uint32_t now_ms);
    Expression BaseExpression(uint32_t now_ms) const;
    bool Asleep(uint32_t now_ms) const;

    void SetBatteryLow(bool low) { battery_low_ = low; }
    float happiness() const { return happiness_; }
    uint32_t idle_ms(uint32_t now_ms) const { return now_ms - last_interaction_ms_; }

private:
    void Touch(uint32_t now_ms) { last_interaction_ms_ = now_ms; }
    void AddHappiness(float d);

    MoodConfig cfg_;
    float happiness_ = 0.6f;
    uint32_t last_interaction_ms_ = 0;
    uint32_t last_tick_ms_ = 0;
    bool battery_low_ = false;
    bool upside_down_ = false;

    // annoyance tracking
    uint32_t tap_window_start_ = 0;
    int taps_in_window_ = 0;
    uint32_t shake_window_start_ = 0;
    int shakes_in_window_ = 0;
    uint32_t variant_ = 0;  // rotates through alternative reactions so they stay fresh
};

}  // namespace pet
