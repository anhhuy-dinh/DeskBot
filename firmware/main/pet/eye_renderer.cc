#include "eye_renderer.h"

#include <esp_random.h>

#include <algorithm>
#include <cmath>

namespace pet {
namespace {

constexpr int kBaseEyeW = 118;
constexpr int kBaseEyeH = 150;
constexpr int kEyeSpacing = 98;  // centre-to-centre half distance
constexpr float kGazePxX = 58.0f;
constexpr float kGazePxY = 42.0f;
constexpr uint32_t kBlinkMs = 150;
constexpr float kPi = 3.14159265f;

lv_color_t Hex(uint32_t rgb) { return lv_color_hex(rgb); }

lv_obj_t* PlainObj(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

}  // namespace

float EyeRenderer::Rand01() { return static_cast<float>(esp_random() % 10000) / 10000.0f; }

void EyeRenderer::Create(lv_obj_t* parent, int width, int height) {
    width_ = width;
    height_ = height;
    theme_ = BuiltinTheme(0);

    root_ = PlainObj(parent);
    lv_obj_set_size(root_, width, height);
    lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);  // receives touch gestures
    lv_obj_add_flag(root_, LV_OBJ_FLAG_GESTURE_BUBBLE);

    CreateEye(left_);
    CreateEye(right_);

    zzz_ = lv_label_create(root_);
    lv_label_set_text(zzz_, "z  Z");
    lv_obj_set_style_text_font(zzz_, &lv_font_montserrat_28, 0);
    lv_obj_add_flag(zzz_, LV_OBJ_FLAG_HIDDEN);

    ApplyColors();
    uint32_t now = lv_tick_get();
    last_tick_ = now;
    next_blink_ = now + 1500;
    next_saccade_ = now + 1000;
    timer_ = lv_timer_create(TimerCb, 33, this);
}

void EyeRenderer::CreateEye(EyeObjs& o) {
    o.eye = PlainObj(root_);
    o.glint = PlainObj(o.eye);
    lv_obj_set_style_radius(o.glint, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o.glint, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(o.glint, 220, 0);
    o.top_lid = PlainObj(o.eye);
    o.bottom_lid = PlainObj(o.eye);
    lv_obj_set_style_radius(o.bottom_lid, LV_RADIUS_CIRCLE, 0);
}

lv_obj_t* EyeRenderer::root() const { return root_; }

void EyeRenderer::SetBaseExpression(Expression e) {
    base_ = e;
    if (react_until_ == 0) shown_ = e;
}

void EyeRenderer::React(Expression e, uint32_t hold_ms) {
    shown_ = e;
    react_until_ = lv_tick_get() + std::max<uint32_t>(hold_ms, 1);
}

void EyeRenderer::SetTheme(const EyeTheme& theme) {
    theme_ = theme;
    ApplyColors();
}

void EyeRenderer::LookAt(float x, float y, uint32_t hold_ms) {
    gaze_tx_ = std::clamp(x, -1.0f, 1.0f);
    gaze_ty_ = std::clamp(y, -1.0f, 1.0f);
    gaze_hold_until_ = lv_tick_get() + hold_ms;
}

void EyeRenderer::Blink() {
    blinking_ = true;
    blink_start_ = lv_tick_get();
}

void EyeRenderer::SetVisible(bool visible) {
    visible_ = visible;
    if (visible) {
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_HIDDEN);
        lv_timer_resume(timer_);
    } else {
        lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(timer_);
    }
}

void EyeRenderer::ApplyColors() {
    if (root_ == nullptr) return;
    lv_color_t eye = Hex(accent_ ? theme_.accent : theme_.eye);
    lv_color_t bg = Hex(theme_.bg);
    lv_obj_set_style_bg_color(root_, bg, 0);
    for (EyeObjs* o : {&left_, &right_}) {
        lv_obj_set_style_bg_color(o->eye, eye, 0);
        lv_obj_set_style_bg_color(o->top_lid, bg, 0);
        lv_obj_set_style_bg_color(o->bottom_lid, bg, 0);
    }
    lv_obj_set_style_text_color(zzz_, Hex(theme_.eye), 0);
}

void EyeRenderer::TimerCb(lv_timer_t* t) {
    static_cast<EyeRenderer*>(lv_timer_get_user_data(t))->Tick();
}

void EyeRenderer::Tick() {
    uint32_t now = lv_tick_get();
    float dt = std::min(0.1f, (now - last_tick_) / 1000.0f);
    last_tick_ = now;
    time_s_ += dt;

    if (react_until_ != 0 && static_cast<int32_t>(now - react_until_) >= 0) {
        react_until_ = 0;
        shown_ = base_;
    }
    const Face& face = FaceFor(shown_);

    float k = ApproachFactor(dt, 14.0f);
    cur_left_ = Lerp(cur_left_, face.left, k);
    cur_right_ = Lerp(cur_right_, face.right, k);
    if (accent_ != face.use_accent) {
        accent_ = face.use_accent;
        ApplyColors();
    }

    // Gaze target: explicit LookAt > expression bias > random saccades.
    if (static_cast<int32_t>(now - gaze_hold_until_) < 0) {
        // keep LookAt target
    } else if (face.gaze_x != 0.0f || face.gaze_y != 0.0f) {
        gaze_tx_ = face.gaze_x;
        gaze_ty_ = face.gaze_y;
    } else if (!face.allow_saccades) {
        gaze_tx_ = gaze_ty_ = 0.0f;
    } else if (static_cast<int32_t>(now - next_saccade_) >= 0) {
        bool centre = Rand01() < 0.3f;
        gaze_tx_ = centre ? 0.0f : (Rand01() - 0.5f) * 1.5f;
        gaze_ty_ = centre ? 0.0f : (Rand01() - 0.5f) * 1.0f;
        next_saccade_ = now + 900 + static_cast<uint32_t>(Rand01() * 2600);
    }
    float gk = ApproachFactor(dt, 20.0f);
    gaze_x_ += (gaze_tx_ - gaze_x_) * gk;
    gaze_y_ += (gaze_ty_ - gaze_y_) * gk;

    // Blink.
    float closed = 0.0f;
    if (face.allow_blink) {
        if (!blinking_ && static_cast<int32_t>(now - next_blink_) >= 0) {
            blinking_ = true;
            blink_start_ = now;
        }
        if (blinking_) {
            int32_t e = static_cast<int32_t>(now - blink_start_);  // negative: double-blink pause
            if (e < 0) {
                closed = 0.0f;
            } else if (e < static_cast<int32_t>(kBlinkMs)) {
                closed = std::sin(kPi * e / kBlinkMs);
            } else if (!double_blink_ && Rand01() < 0.18f) {
                double_blink_ = true;
                blink_start_ = now + 60;
            } else {
                blinking_ = false;
                double_blink_ = false;
                next_blink_ = now + 2000 + static_cast<uint32_t>(Rand01() * 4000);
            }
        }
    } else {
        blinking_ = false;
    }
    float extra_h = (1.0f - 0.92f * closed) * (1.0f + 0.02f * std::sin(time_s_ * 2.2f));

    // Procedural motion.
    float ldx = 0, ldy = 0, rdx = 0, rdy = 0;
    switch (face.motion) {
        case Motion::Bounce:
            ldy = rdy = -std::fabs(std::sin(time_s_ * 7.0f)) * 10.0f;
            break;
        case Motion::Shiver:
            ldx = rdx = (Rand01() - 0.5f) * 6.0f;
            ldy = rdy = (Rand01() - 0.5f) * 6.0f;
            break;
        case Motion::Spin:
            ldx = std::cos(time_s_ * 6.0f) * 16.0f;
            ldy = std::sin(time_s_ * 6.0f) * 16.0f;
            rdx = -ldx;
            rdy = -ldy;
            break;
        case Motion::Float:
            ldy = rdy = std::sin(time_s_ * 1.6f) * 6.0f;
            break;
        case Motion::None:
            break;
    }

    int cx = width_ / 2 + static_cast<int>(gaze_x_ * kGazePxX);
    int cy = height_ / 2 + static_cast<int>(gaze_y_ * kGazePxY);
    int spacing = static_cast<int>(kEyeSpacing * theme_.size);
    // Perspective: the eye on the side we look towards grows a little.
    EyeShape l = cur_left_, r = cur_right_;
    l.w *= 1.0f - 0.07f * gaze_x_;
    r.w *= 1.0f + 0.07f * gaze_x_;
    LayoutEye(left_, l, false, cx - spacing + (int)ldx, cy + (int)ldy, extra_h, face.glint);
    LayoutEye(right_, r, true, cx + spacing + (int)rdx, cy + (int)rdy, extra_h, face.glint);

    UpdateZzz(time_s_);
}

void EyeRenderer::LayoutEye(EyeObjs& o, const EyeShape& s, bool mirror, int cx, int cy,
                            float extra_h, bool glint) {
    float sz = theme_.size;
    int w = std::max(8, static_cast<int>(kBaseEyeW * sz * s.w));
    int h = std::max(6, static_cast<int>(kBaseEyeH * sz * s.h * extra_h));
    int y_off = static_cast<int>(s.dy * kBaseEyeH * sz);
    lv_obj_set_size(o.eye, w, h);
    lv_obj_set_pos(o.eye, cx - w / 2, cy + y_off - h / 2);
    float rf = std::clamp(s.radius * theme_.roundness, 0.0f, 0.5f);
    lv_obj_set_style_radius(o.eye, static_cast<int>(std::min(w, h) * rf), 0);

    // Top lid: a wide background-coloured block whose bottom edge sits top_lid*h into the
    // eye, rotated around its bottom centre for angry/sad brows.
    bool top_visible = s.top_lid > 0.01f || std::fabs(s.top_tilt) > 0.5f;
    if (top_visible) {
        int lw = w * 2, lh = h + 8;
        lv_obj_remove_flag(o.top_lid, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.top_lid, lw, lh);
        lv_obj_set_pos(o.top_lid, -w / 2, static_cast<int>(s.top_lid * h) - lh);
        lv_obj_set_style_transform_pivot_x(o.top_lid, lw / 2, 0);
        lv_obj_set_style_transform_pivot_y(o.top_lid, lh, 0);
        float tilt = mirror ? -s.top_tilt : s.top_tilt;
        lv_obj_set_style_transform_rotation(o.top_lid, static_cast<int>(tilt * 10.0f), 0);
    } else {
        lv_obj_add_flag(o.top_lid, LV_OBJ_FLAG_HIDDEN);
    }

    // Bottom lid: a big rounded blob rising from below makes the smiling "^" eye.
    if (s.bottom_lid > 0.01f) {
        int bw = w * 3 / 2, bh = h * 6 / 5;
        lv_obj_remove_flag(o.bottom_lid, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.bottom_lid, bw, bh);
        lv_obj_set_pos(o.bottom_lid, (w - bw) / 2, static_cast<int>(h * (1.0f - s.bottom_lid)));
    } else {
        lv_obj_add_flag(o.bottom_lid, LV_OBJ_FLAG_HIDDEN);
    }

    if (glint && h > 40) {
        int g = std::max(6, w * 16 / 100);
        lv_obj_remove_flag(o.glint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.glint, g, g);
        lv_obj_set_pos(o.glint, w * 62 / 100, h * 14 / 100);
    } else {
        lv_obj_add_flag(o.glint, LV_OBJ_FLAG_HIDDEN);
    }
}

void EyeRenderer::UpdateZzz(float t) {
    if (shown_ != Expression::Asleep) {
        lv_obj_add_flag(zzz_, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(zzz_, LV_OBJ_FLAG_HIDDEN);
    float phase = std::fmod(t * 0.5f, 1.0f);  // rises and fades every 2 s
    lv_obj_set_pos(zzz_, width_ / 2 + 70 + (int)(phase * 20), height_ / 2 - 120 - (int)(phase * 40));
    lv_obj_set_style_text_opa(zzz_, static_cast<lv_opa_t>(255 * (1.0f - phase)), 0);
}

}  // namespace pet
