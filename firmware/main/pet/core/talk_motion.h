// The face's motion while it speaks: pure logic, host-testable.
//
// The voice's mouth level (0..1, already an envelope) drives a few small, smooth moves of
// the eyes: they lift a little and stretch taller on louder syllables, and the head rocks
// gently from side to side while the speech goes on. A pause after a phrase may bring a
// blink. Silence means no motion at all: every move fades to exactly zero.
#pragma once

#include <cstdint>

namespace pet {

struct TalkPose {
    float lift = 0;     // px the eyes move up (>= 0)
    float stretch = 0;  // eye height grows by this fraction (width shrinks by half of it)
    float rock = 0;     // px: the left eye moves down by this, the right eye up (a head tilt)
    bool blink = false; // blink now (once, at a pause after a phrase)
};

class TalkMotion {
public:
    static constexpr float kLiftPx = 7.0f;
    static constexpr float kStretch = 0.07f;
    static constexpr float kRockPx = 4.0f;

    void Reset();
    // Advances by dt seconds with the voice's level now.
    TalkPose Update(float dt, float level);
    bool active() const { return syll_ > 0 || energy_ > 0; }

private:
    float syll_ = 0;     // the level, smoothed (~10 Hz): syllables
    float energy_ = 0;   // slower (~1.5 Hz): is there speech going on
    float phase_ = 0;    // the rock's phase, advanced only while speaking
    float voiced_s_ = 0; // speech since the last pause
    float quiet_s_ = 0;  // quiet since the last voiced moment
    float since_blink_s_ = 10;
};

}  // namespace pet
