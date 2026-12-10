// Classifies a touch stroke into pet gestures. Pure logic (host-testable).
#pragma once

#include <cstdint>

namespace pet {

enum class TouchGesture : uint8_t {
    None,
    Tap,
    LongPress,  // reported while still held (Poll), once per press
    Hold,       // held still for 5 s (opens the settings); after LongPress, once per press
    Pet,        // stroking back and forth
    SwipeUp,
    SwipeDown,
    SwipeLeft,
    SwipeRight,
    DoubleTap,  // a second tap soon after a Tap, near it (reported instead of that Tap)
};

class TouchGestureTracker {
public:
    void Press(int x, int y, uint32_t now_ms);
    void Move(int x, int y, uint32_t now_ms);
    // Returns LongPress once when the finger has been held still long enough.
    TouchGesture Poll(uint32_t now_ms);
    // The first tap of a double tap is still reported as Tap (single taps never wait); a
    // second one within kDoubleTapMs of its release and kDoubleTapDist px of it is DoubleTap.
    TouchGesture Release(int x, int y, uint32_t now_ms);
    // How long the finger has been held without drifting (0 when not pressed or it moved).
    uint32_t HeldStillMs(uint32_t now_ms) const;
    static constexpr uint32_t kHoldMs = 5000;
    static constexpr uint32_t kDoubleTapMs = 350;
    static constexpr uint32_t kTapMaxMs = 350;  // a tap's longest press
    static constexpr int kDoubleTapDist = 60;  // px, |dx| + |dy| between the taps

    bool pressed() const { return pressed_; }
    int start_x() const { return x0_; }
    int start_y() const { return y0_; }

private:
    bool pressed_ = false;
    bool long_fired_ = false;
    bool hold_fired_ = false;
    int x0_ = 0, y0_ = 0, lx_ = 0, ly_ = 0;
    int last_dx_sign_ = 0, last_dy_sign_ = 0;
    int reversals_ = 0;
    float path_ = 0;
    int max_disp_ = 0;
    uint32_t t0_ = 0;
    bool tap_pending_ = false;  // the last stroke was a Tap that a second one can pair with
    int tap_x_ = 0, tap_y_ = 0;
    uint32_t tap_ms_ = 0;       // its release time

    TouchGesture Classify(int x, int y, uint32_t now_ms);
};

}  // namespace pet
