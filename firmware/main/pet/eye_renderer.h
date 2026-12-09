// Procedural eye renderer built from plain LVGL objects (no bitmaps).
// All methods must be called with the LVGL/display lock held; Tick() runs from an LVGL timer.
#pragma once

#include <lvgl.h>

#include <cstdint>

#include "expressions.h"
#include "themes.h"

namespace pet {

class EyeRenderer {
public:
    EyeRenderer() = default;
    EyeRenderer(const EyeRenderer&) = delete;
    EyeRenderer& operator=(const EyeRenderer&) = delete;

    void Create(lv_obj_t* parent, int width, int height);
    lv_obj_t* root() const;

    // The resting expression (mood). Reactions temporarily override it.
    void SetBaseExpression(Expression e);
    // Show `e` for `hold_ms`, then return to the base expression.
    void React(Expression e, uint32_t hold_ms);
    Expression current() const { return shown_; }
    Expression base() const { return base_; }

    void SetTheme(const EyeTheme& theme);
    // Look towards x,y in -1..1 for hold_ms (overrides random saccades).
    void LookAt(float x, float y, uint32_t hold_ms);
    void Blink();
    void SetVisible(bool visible);
    bool visible() const { return visible_; }

private:
    struct EyeObjs {
        lv_obj_t* eye = nullptr;
        lv_obj_t* glint = nullptr;
        lv_obj_t* top_lid = nullptr;
        lv_obj_t* bottom_lid = nullptr;
    };

    static void TimerCb(lv_timer_t* t);
    void Tick();
    void CreateEye(EyeObjs& o);
    void LayoutEye(EyeObjs& o, const EyeShape& s, bool mirror, int cx, int cy, float extra_h,
                   bool glint);
    void ApplyColors();
    void UpdateZzz(float t);
    static float Rand01();

    lv_obj_t* root_ = nullptr;
    lv_obj_t* zzz_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    EyeObjs left_{}, right_{};
    int width_ = 0, height_ = 0;
    EyeTheme theme_{};
    bool visible_ = true;

    Expression base_ = Expression::Neutral;
    Expression shown_ = Expression::Neutral;
    uint32_t react_until_ = 0;

    EyeShape cur_left_{}, cur_right_{};
    bool accent_ = false;

    // gaze
    float gaze_x_ = 0, gaze_y_ = 0, gaze_tx_ = 0, gaze_ty_ = 0;
    uint32_t gaze_hold_until_ = 0, next_saccade_ = 0;

    // blink
    uint32_t next_blink_ = 0, blink_start_ = 0;
    bool blinking_ = false, double_blink_ = false;

    uint32_t last_tick_ = 0;
    float time_s_ = 0;
};

}  // namespace pet
