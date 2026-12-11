// Procedural eye renderer built from plain LVGL objects (no bitmaps).
// All methods must be called with the LVGL/display lock held; Tick() runs from an LVGL timer.
#pragma once

#include <lvgl.h>

#include <cstdint>

#include "expressions.h"
#include "accessories.h"
#include "talk_motion.h"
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
    // Draws a mouth under the eyes (eyes move up a little to make room).
    void SetMouthEnabled(bool enabled);
    // Opens the mouth for speech, 0 (closed: the expression's own mouth) .. 1 (wide). The
    // level is already smoothed (MouthEnvelope); it shows on the next frame as is. It also
    // animates the eyes while speaking (TalkMotion: lift, stretch, a gentle rock, blinks).
    void SetTalkLevel(float level);

private:
    static constexpr int kMaxGlyphPts = 64;
    static constexpr int kMouthPts = 25;

    struct EyeObjs {
        lv_obj_t* eye = nullptr;  // filled with the shadow colour
        lv_obj_t* mid = nullptr;  // half-shadow band
        lv_obj_t* lit = nullptr;  // lit face of the eye; leaves a shadow crescent bottom-right
        lv_obj_t* glint = nullptr;
        lv_obj_t* top_lid = nullptr;
        lv_obj_t* bottom_lid = nullptr;
        lv_obj_t* glyph = nullptr;  // lv_line for symbol eyes
        lv_obj_t* tear = nullptr;
        lv_obj_t* blush = nullptr;
        lv_point_precise_t pts[kMaxGlyphPts];
    };

    static void TimerCb(lv_timer_t* t);
    static void AccessoryDrawCb(lv_event_t* e);
    // Rebuilds the accessory parts for the theme and the face's resting place.
    void BuildAccessories();
    void LayoutAccessories(int dx, int dy);
    bool MouthShown() const { return mouth_enabled_ && theme_.mouth != MouthStyle::None; }
    // The theme's resting eye size and eye-centre distance from the face centre, px.
    float EyeW() const;
    float EyeH() const;
    int Spacing() const;
    void Tick();
    void CreateEye(EyeObjs& o);
    void LayoutEye(EyeObjs& o, const EyeShape& s, bool mirror, int cx, int cy, float extra_h,
                   bool glint);
    void ApplyColors();
    void LayoutGlyph(EyeObjs& o, const Face& face, bool mirror, int cx, int cy, float scale);
    void LayoutExtras(EyeObjs& o, const Face& face, bool mirror, int cx, int cy, int w, int h);
    void LayoutMouth(const MouthShape& m, int cx, int cy);
    // Sets an lv_line from absolute root coordinates, sizing the object to just the stroke.
    static void SetPolyline(lv_obj_t* line, lv_point_precise_t* pts, int n, int stroke);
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
    MouthShape cur_mouth_{};
    bool mouth_enabled_ = true;
    float talk_level_ = 0;
    TalkMotion talk_motion_;
    lv_obj_t* mouth_line_ = nullptr;
    lv_obj_t* mouth_box_ = nullptr;   // clips mouth_fill_ to make a "D" grin
    lv_obj_t* mouth_fill_ = nullptr;
    lv_point_precise_t mouth_pts_[kMouthPts];
    // The theme's accessories: one object for the head ones, one for the face ones (both
    // over the eyes, so the eyelids never hide them), each drawn by
    // AccessoryDrawCb from parts in screen coordinates for the resting face (the object
    // just moves with the face). Parts live in PSRAM.
    struct AccLayer {
        lv_obj_t* obj = nullptr;
        int first = 0, count = 0;  // range in acc_->parts
        int x = 0, y = 0;          // resting top-left of the object
    };
    struct AccStore {
        AccessoryParts scratch;
        AccPart parts[kAccessoryCount * AccessoryParts::kMax];
    };
    AccStore* acc_ = nullptr;
    AccLayer acc_head_{}, acc_face_{};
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
