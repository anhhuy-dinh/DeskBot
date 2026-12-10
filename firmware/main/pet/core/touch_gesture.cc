#include "touch_gesture.h"

#include <cmath>
#include <cstdlib>

namespace pet {
namespace {
constexpr uint32_t kTapMaxMs = 350;
constexpr int kTapMaxDisp = 25;
constexpr uint32_t kLongPressMs = 700;
constexpr int kLongPressMaxDisp = 30;
constexpr int kSwipeMinDisp = 110;
constexpr uint32_t kSwipeMaxMs = 700;
constexpr float kPetMinPath = 220.0f;
constexpr uint32_t kPetMinMs = 350;
constexpr int kStepNoise = 6;  // px; ignore jitter when counting reversals
}  // namespace

void TouchGestureTracker::Press(int x, int y, uint32_t now) {
    pressed_ = true;
    long_fired_ = false;
    hold_fired_ = false;
    x0_ = lx_ = x;
    y0_ = ly_ = y;
    last_dx_sign_ = last_dy_sign_ = 0;
    reversals_ = 0;
    path_ = 0;
    max_disp_ = 0;
    t0_ = now;
}

void TouchGestureTracker::Move(int x, int y, uint32_t now) {
    (void)now;
    if (!pressed_) return;
    int dx = x - lx_, dy = y - ly_;
    if (std::abs(dx) < kStepNoise && std::abs(dy) < kStepNoise) return;
    path_ += std::sqrt(static_cast<float>(dx * dx + dy * dy));
    int sx = dx > kStepNoise ? 1 : (dx < -kStepNoise ? -1 : 0);
    int sy = dy > kStepNoise ? 1 : (dy < -kStepNoise ? -1 : 0);
    if (sx != 0) {
        if (last_dx_sign_ != 0 && sx != last_dx_sign_) ++reversals_;
        last_dx_sign_ = sx;
    }
    if (sy != 0) {
        if (last_dy_sign_ != 0 && sy != last_dy_sign_) ++reversals_;
        last_dy_sign_ = sy;
    }
    lx_ = x;
    ly_ = y;
    int disp = std::abs(x - x0_) + std::abs(y - y0_);
    if (disp > max_disp_) max_disp_ = disp;
}

TouchGesture TouchGestureTracker::Poll(uint32_t now) {
    if (pressed_ && !long_fired_ && now - t0_ >= kLongPressMs && max_disp_ <= kLongPressMaxDisp) {
        long_fired_ = true;
        return TouchGesture::LongPress;
    }
    if (pressed_ && long_fired_ && !hold_fired_ && HeldStillMs(now) >= kHoldMs) {
        hold_fired_ = true;
        return TouchGesture::Hold;
    }
    return TouchGesture::None;
}

uint32_t TouchGestureTracker::HeldStillMs(uint32_t now) const {
    if (!pressed_ || max_disp_ > kLongPressMaxDisp) return 0;
    return now - t0_;
}

TouchGesture TouchGestureTracker::Release(int x, int y, uint32_t now) {
    if (!pressed_) return TouchGesture::None;
    Move(x, y, now);
    pressed_ = false;
    TouchGesture g = Classify(x, y, now);
    if (g != TouchGesture::Tap) {
        tap_pending_ = false;
        return g;
    }
    // Measured from the first tap's release to this one's press (wrap-safe).
    int32_t gap = static_cast<int32_t>(t0_ - tap_ms_);
    if (tap_pending_ && gap >= 0 && static_cast<uint32_t>(gap) <= kDoubleTapMs &&
        std::abs(x0_ - tap_x_) + std::abs(y0_ - tap_y_) <= kDoubleTapDist) {
        tap_pending_ = false;  // a third tap starts over
        return TouchGesture::DoubleTap;
    }
    tap_pending_ = true;
    tap_x_ = x0_;
    tap_y_ = y0_;
    tap_ms_ = now;
    return TouchGesture::Tap;
}

TouchGesture TouchGestureTracker::Classify(int x, int y, uint32_t now) {
    if (long_fired_) return TouchGesture::None;
    uint32_t dur = now - t0_;
    int dx = x - x0_, dy = y - y0_;
    int adx = std::abs(dx), ady = std::abs(dy);

    if (path_ >= kPetMinPath && dur >= kPetMinMs && reversals_ >= 2) return TouchGesture::Pet;
    if (dur <= kSwipeMaxMs && (adx >= kSwipeMinDisp || ady >= kSwipeMinDisp) &&
        path_ < 1.6f * static_cast<float>(adx > ady ? adx : ady)) {
        if (ady > adx) return dy > 0 ? TouchGesture::SwipeDown : TouchGesture::SwipeUp;
        return dx > 0 ? TouchGesture::SwipeRight : TouchGesture::SwipeLeft;
    }
    if (dur <= kTapMaxMs && max_disp_ <= kTapMaxDisp) return TouchGesture::Tap;
    if (path_ >= kPetMinPath * 1.5f) return TouchGesture::Pet;  // long slow stroke
    return TouchGesture::None;
}

}  // namespace pet
