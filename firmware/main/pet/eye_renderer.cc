#include "eye_renderer.h"

#include <esp_heap_caps.h>
#include <esp_random.h>

#include <algorithm>
#include <cmath>

namespace pet {
namespace {

constexpr float kGazePxX = 58.0f;
constexpr float kGazePxY = 42.0f;
constexpr uint32_t kBlinkMs = 150;
constexpr float kPi = 3.14159265f;
constexpr int kFaceLift = 24;     // eyes move up this much when the mouth is shown
constexpr int kMouthDrop = 100;   // mouth centre below the screen centre
constexpr float kMouthHalfW = 42.0f;
constexpr uint32_t kTearColor = 0x7FD8FF;
constexpr uint32_t kBlushColor = 0xFF6F91;

lv_color_t Hex(uint32_t rgb) { return lv_color_hex(rgb); }

lv_obj_t* LineObj(lv_obj_t* parent) {
    lv_obj_t* l = lv_line_create(parent);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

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

    mouth_line_ = LineObj(root_);
    mouth_box_ = PlainObj(root_);
    lv_obj_set_style_bg_opa(mouth_box_, LV_OPA_TRANSP, 0);
    mouth_fill_ = PlainObj(mouth_box_);
    lv_obj_set_style_radius(mouth_fill_, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_flag(mouth_box_, LV_OBJ_FLAG_HIDDEN);

    acc_head_.obj = PlainObj(root_);  // over the eyes and mouth
    acc_face_.obj = PlainObj(root_);
    for (AccLayer* l : {&acc_head_, &acc_face_}) {
        lv_obj_set_style_bg_opa(l->obj, LV_OPA_TRANSP, 0);
        lv_obj_add_event_cb(l->obj, AccessoryDrawCb, LV_EVENT_DRAW_MAIN, this);
        lv_obj_add_flag(l->obj, LV_OBJ_FLAG_HIDDEN);
    }
    acc_ = static_cast<AccStore*>(heap_caps_malloc(sizeof(AccStore), MALLOC_CAP_SPIRAM));

    zzz_ = lv_label_create(root_);
    lv_label_set_text(zzz_, "z  Z");
    lv_obj_set_style_text_font(zzz_, &lv_font_montserrat_28, 0);
    lv_obj_add_flag(zzz_, LV_OBJ_FLAG_HIDDEN);

    ApplyColors();
    BuildAccessories();
    uint32_t now = lv_tick_get();
    last_tick_ = now;
    next_blink_ = now + 1500;
    next_saccade_ = now + 1000;
    timer_ = lv_timer_create(TimerCb, 33, this);
}

void EyeRenderer::CreateEye(EyeObjs& o) {
    o.eye = PlainObj(root_);
    o.mid = PlainObj(o.eye);
    o.lit = PlainObj(o.eye);
    o.glint = PlainObj(o.eye);
    lv_obj_set_style_radius(o.glint, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o.glint, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(o.glint, 220, 0);
    o.top_lid = PlainObj(o.eye);
    o.bottom_lid = PlainObj(o.eye);
    lv_obj_set_style_radius(o.bottom_lid, LV_RADIUS_CIRCLE, 0);
    o.glyph = LineObj(root_);
    o.tear = PlainObj(root_);
    lv_obj_set_style_radius(o.tear, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o.tear, Hex(kTearColor), 0);
    lv_obj_add_flag(o.tear, LV_OBJ_FLAG_HIDDEN);
    o.blush = PlainObj(root_);
    lv_obj_set_style_radius(o.blush, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o.blush, Hex(kBlushColor), 0);
    lv_obj_set_style_bg_opa(o.blush, 210, 0);
    lv_obj_add_flag(o.blush, LV_OBJ_FLAG_HIDDEN);
}

void EyeRenderer::SetMouthEnabled(bool enabled) {
    mouth_enabled_ = enabled;
    if (root_ == nullptr) return;
    if (!MouthShown()) {
        lv_obj_add_flag(mouth_line_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(mouth_box_, LV_OBJ_FLAG_HIDDEN);
    }
    BuildAccessories();  // the face moves up for the mouth
}

float EyeRenderer::EyeW() const { return kBaseEyeW * theme_.size * theme_.eye_w; }
float EyeRenderer::EyeH() const { return kBaseEyeH * theme_.size * theme_.eye_h; }
int EyeRenderer::Spacing() const { return static_cast<int>(EyeSpacingPx(theme_, static_cast<float>(width_))); }

void EyeRenderer::SetTalkLevel(float level) { talk_level_ = std::clamp(level, 0.0f, 1.0f); }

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
    SetMouthEnabled(mouth_enabled_);  // hides the mouth for "none"; rebuilds accessories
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
    // Light comes from the top left: the eye's bottom and right edges fall into shadow.
    lv_color_t shade = lv_color_darken(eye, 120);
    lv_color_t mid = lv_color_darken(eye, 60);
    for (EyeObjs* o : {&left_, &right_}) {
        lv_obj_set_style_bg_color(o->eye, shade, 0);
        lv_obj_set_style_bg_color(o->mid, mid, 0);
        lv_obj_set_style_bg_color(o->lit, eye, 0);
        lv_obj_set_style_line_color(o->glyph, eye, 0);
        lv_obj_set_style_bg_color(o->top_lid, bg, 0);
        lv_obj_set_style_bg_color(o->bottom_lid, bg, 0);
    }
    lv_obj_set_style_text_color(zzz_, Hex(theme_.eye), 0);
    lv_obj_set_style_line_color(mouth_line_, eye, 0);
    lv_obj_set_style_bg_color(mouth_fill_, mid, 0);
    for (AccLayer* l : {&acc_head_, &acc_face_}) lv_obj_invalidate(l->obj);  // theme colours
}

void EyeRenderer::BuildAccessories() {
    if (root_ == nullptr) return;
    acc_head_.count = acc_face_.count = 0;
    if (acc_ != nullptr && theme_.accessories != 0) {
        FaceAnchors f;
        f.screen_cx = f.cx = width_ / 2.0f;
        f.screen_cy = height_ / 2.0f;
        f.screen_r = std::min(width_, height_) / 2.0f;
        f.cy = height_ / 2.0f - (MouthShown() ? kFaceLift * theme_.size : 0);
        f.spacing = EyeSpacingPx(theme_, static_cast<float>(width_));
        f.eye_w = EyeW();
        f.eye_h = EyeH();
        f.size = theme_.size;
        // Head layer first, then face, each in bit order (later parts draw on top).
        int n = 0;
        for (int front = 0; front < 2; ++front) {
            AccLayer& l = front ? acc_face_ : acc_head_;
            l.first = n;
            for (int b = 0; b < kAccessoryCount; ++b) {
                Accessory a = static_cast<Accessory>(1u << b);
                if (!theme_.Has(a) || AccessoryOnFace(a) != (front == 1)) continue;
                MakeAccessory(a, f, &acc_->scratch);
                for (int i = 0; i < acc_->scratch.count; ++i) acc_->parts[n++] = acc_->scratch.parts[i];
            }
            l.count = n - l.first;
        }
    }
    for (AccLayer* l : {&acc_head_, &acc_face_}) {
        if (l->count == 0) {
            lv_obj_add_flag(l->obj, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        float x1, y1, x2, y2;
        AccessoryBounds(&acc_->parts[l->first], l->count, &x1, &y1, &x2, &y2);
        l->x = static_cast<int>(std::floor(x1)) - 1;
        l->y = static_cast<int>(std::floor(y1)) - 1;
        lv_obj_set_size(l->obj, static_cast<int>(std::ceil(x2)) + 2 - l->x, static_cast<int>(std::ceil(y2)) + 2 - l->y);
        lv_obj_set_pos(l->obj, l->x, l->y);
        lv_obj_remove_flag(l->obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(l->obj);
    }
}

// The accessories ride with the face (gaze and bounce): dx, dy from its resting place.
void EyeRenderer::LayoutAccessories(int dx, int dy) {
    for (AccLayer* l : {&acc_head_, &acc_face_}) {
        if (l->count == 0) continue;
        int x = l->x + dx, y = l->y + dy;
        if (lv_obj_get_x(l->obj) != x || lv_obj_get_y(l->obj) != y) lv_obj_set_pos(l->obj, x, y);
    }
}

// Draws one layer's parts (triangles, circles, rounded boxes, rings, lines), with colours
// from the theme, lit from the top left.
void EyeRenderer::AccessoryDrawCb(lv_event_t* e) {
    auto* self = static_cast<EyeRenderer*>(lv_event_get_user_data(e));
    lv_obj_t* obj = static_cast<lv_obj_t*>(lv_event_get_target(e));
    const AccLayer& l = obj == self->acc_face_.obj ? self->acc_face_ : self->acc_head_;
    if (self->acc_ == nullptr || l.count == 0) return;
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t box;
    lv_obj_get_coords(obj, &box);
    // Parts are in resting screen coordinates; the object's top left is (l.x, l.y) there.
    float ox = static_cast<float>(box.x1 - l.x), oy = static_cast<float>(box.y1 - l.y);
    lv_color_t accent = Hex(self->theme_.accent), eye = Hex(self->theme_.eye);
    auto color = [&](AccPaint p) {
        switch (p) {
            case AccPaint::AccentLit: return accent;
            case AccPaint::AccentMid: return lv_color_darken(accent, 45);
            case AccPaint::AccentShadow: return lv_color_darken(accent, 100);
            case AccPaint::EyeLit: return eye;
            case AccPaint::EyeMid: return lv_color_darken(eye, 60);
            case AccPaint::Light: return Hex(0xF4F4F8);
        }
        return accent;
    };
    auto px = [](float v) { return static_cast<int32_t>(std::lround(v)); };
    for (int i = 0; i < l.count; ++i) {
        const AccPart& p = self->acc_->parts[l.first + i];
        switch (p.kind) {
            case AccKind::Tri: {
                lv_draw_triangle_dsc_t d;
                lv_draw_triangle_dsc_init(&d);
                d.color = color(p.paint);
                d.opa = p.opa;
                for (int k = 0; k < 3; ++k) {
                    d.p[k].x = static_cast<lv_value_precise_t>(p.p[k].x + ox);
                    d.p[k].y = static_cast<lv_value_precise_t>(p.p[k].y + oy);
                }
                lv_draw_triangle(layer, &d);
                break;
            }
            case AccKind::Circle:
            case AccKind::Rect:
            case AccKind::Ring: {
                lv_draw_rect_dsc_t d;
                lv_draw_rect_dsc_init(&d);
                lv_area_t a;
                if (p.kind == AccKind::Circle) {
                    a = {px(p.p[0].x - p.r + ox), px(p.p[0].y - p.r + oy), px(p.p[0].x + p.r + ox), px(p.p[0].y + p.r + oy)};
                    d.radius = LV_RADIUS_CIRCLE;
                } else {
                    a = {px(p.p[0].x + ox), px(p.p[0].y + oy), px(p.p[1].x + ox), px(p.p[1].y + oy)};
                    d.radius = px(p.r);
                }
                if (p.kind == AccKind::Ring) {
                    d.bg_opa = LV_OPA_TRANSP;
                    d.border_color = color(p.paint);
                    d.border_width = std::max<int32_t>(1, px(p.w));
                    d.border_opa = p.opa;
                } else {
                    d.bg_color = color(p.paint);
                    d.bg_opa = p.opa;
                }
                lv_draw_rect(layer, &d, &a);
                break;
            }
            case AccKind::Line: {
                lv_draw_line_dsc_t d;
                lv_draw_line_dsc_init(&d);
                d.color = color(p.paint);
                d.opa = p.opa;
                d.width = std::max<int32_t>(1, px(p.w));
                d.round_start = d.round_end = 1;
                d.p1.x = p.p[0].x + ox;
                d.p1.y = p.p[0].y + oy;
                d.p2.x = p.p[1].x + ox;
                d.p2.y = p.p[1].y + oy;
                lv_draw_line(layer, &d);
                break;
            }
        }
    }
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
    cur_mouth_ = Lerp(cur_mouth_, face.mouth, k);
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

    // Speaking: the eyes lift and stretch a little on louder syllables, the head rocks
    // gently while the speech goes on, and a pause after a phrase may bring a blink.
    // Nothing moves in silence (TalkMotion settles to exactly zero).
    float mouth_dy = (ldy + rdy) / 2, mouth_dx = (ldx + rdx) / 2;
    TalkPose talk = talk_motion_.Update(dt, talk_level_);
    if (talk.blink && face.allow_blink && !blinking_) {
        blinking_ = true;
        blink_start_ = now;
    }
    ldy += talk.rock - talk.lift;
    rdy += -talk.rock - talk.lift;

    int lift = MouthShown() ? static_cast<int>(kFaceLift * theme_.size) : 0;
    int cx = width_ / 2 + static_cast<int>(gaze_x_ * kGazePxX);
    int cy = height_ / 2 - lift + static_cast<int>(gaze_y_ * kGazePxY);
    int spacing = Spacing();
    // Accessories ride on the face: the gaze, and the eyes' bounce (their mean).
    LayoutAccessories(cx - width_ / 2, cy - (height_ / 2 - lift) + static_cast<int>((ldy + rdy) / 2));
    // Perspective: the eye on the side we look towards grows a little.
    EyeShape l = cur_left_, r = cur_right_;
    l.w *= 1.0f - 0.07f * gaze_x_;
    r.w *= 1.0f + 0.07f * gaze_x_;
    for (EyeShape* e : {&l, &r}) {
        e->h *= 1.0f + talk.stretch;
        e->w *= 1.0f - 0.5f * talk.stretch;
    }
    bool glyph = face.glyph != Glyph::None;
    for (int side = 0; side < 2; ++side) {
        EyeObjs& o = side ? right_ : left_;
        const EyeShape& shape = side ? r : l;
        int ex = cx + (side ? spacing + (int)rdx : -spacing + (int)ldx);
        int ey = cy + (int)(side ? rdy : ldy);
        if (glyph) {
            lv_obj_add_flag(o.eye, LV_OBJ_FLAG_HIDDEN);
            LayoutGlyph(o, face, side == 1, ex, ey, shape.w);
        } else {
            lv_obj_remove_flag(o.eye, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(o.glyph, LV_OBJ_FLAG_HIDDEN);
            LayoutEye(o, shape, side == 1, ex, ey, extra_h, face.glint && theme_.glint);
        }
        int w = static_cast<int>(EyeW() * shape.w);
        int h = static_cast<int>(EyeH() * shape.h);
        LayoutExtras(o, face, side == 1, ex, ey + static_cast<int>(shape.dy * EyeH()), w, h);
    }

    if (MouthShown()) {
        // The mouth follows the gaze a little less than the eyes do (parallax).
        // (The eyes' talk motion stays theirs: the mouth keeps its place.)
        int mx = width_ / 2 + static_cast<int>(gaze_x_ * kGazePxX * 0.6f) + (int)mouth_dx;
        int my = height_ / 2 + static_cast<int>(kMouthDrop * theme_.size) +
                 static_cast<int>(gaze_y_ * kGazePxY * 0.5f) + (int)mouth_dy;
        MouthShape mouth = cur_mouth_;
        if (talk_level_ > 0.0f) {
            // Speaking: the expression's mouth opens with the voice ("D" when smiling, "O" otherwise).
            mouth.open = std::max(mouth.open, 0.9f * talk_level_);
            mouth.wave = 0.0f;
            mouth.cat = false;
        } else if (theme_.mouth == MouthStyle::Cat && mouth.open <= 0.08f) {
            mouth.cat = true;  // the theme's resting mouth is a cat's "w"
        }
        LayoutMouth(mouth, mx, my);
    }

    UpdateZzz(time_s_);
}

void EyeRenderer::LayoutEye(EyeObjs& o, const EyeShape& s, bool mirror, int cx, int cy,
                            float extra_h, bool glint) {
    int w = std::max(8, static_cast<int>(EyeW() * s.w));
    int h = std::max(6, static_cast<int>(EyeH() * s.h * extra_h));
    int y_off = static_cast<int>(s.dy * EyeH());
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

    // Shading: the lit face and a half-shadow band are anchored top-left with the eye's own
    // corner radius, so a soft crescent of shadow shows along the bottom and right edges and is
    // widest in the bottom-right corner.
    if (h > 24 && theme_.shading) {
        int sx = std::max(3, w * 11 / 100), sy = std::max(3, h * 10 / 100);
        int mw = w - sx / 2, mh = h - sy / 2, lw = w - sx, lh = h - sy;
        lv_obj_remove_flag(o.mid, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(o.lit, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.mid, mw, mh);
        lv_obj_set_pos(o.mid, 0, 0);
        lv_obj_set_style_radius(o.mid, static_cast<int>(std::min(mw, mh) * rf), 0);
        lv_obj_set_size(o.lit, lw, lh);
        lv_obj_set_pos(o.lit, 0, 0);
        lv_obj_set_style_radius(o.lit, static_cast<int>(std::min(lw, lh) * rf), 0);
    } else {
        // Nearly closed (blink): one flat colour reads better than a sliver of shadow.
        // Themes without shading are always flat.
        lv_obj_add_flag(o.mid, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.lit, w, h);
        lv_obj_set_pos(o.lit, 0, 0);
        lv_obj_set_style_radius(o.lit, static_cast<int>(std::min(w, h) * rf), 0);
    }

    if (glint && h > 40) {
        int g = std::max(6, w * 16 / 100);
        lv_obj_remove_flag(o.glint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.glint, g, g);
        lv_obj_set_pos(o.glint, w * 20 / 100, h * 14 / 100);  // highlight on the lit side
    } else {
        lv_obj_add_flag(o.glint, LV_OBJ_FLAG_HIDDEN);
    }
}

void EyeRenderer::SetPolyline(lv_obj_t* line, lv_point_precise_t* pts, int n, int stroke) {
    float minx = pts[0].x, miny = pts[0].y, maxx = minx, maxy = miny;
    for (int i = 1; i < n; ++i) {
        minx = std::min<float>(minx, pts[i].x);
        miny = std::min<float>(miny, pts[i].y);
        maxx = std::max<float>(maxx, pts[i].x);
        maxy = std::max<float>(maxy, pts[i].y);
    }
    int pad = stroke / 2 + 2;
    int ox = static_cast<int>(minx) - pad, oy = static_cast<int>(miny) - pad;
    for (int i = 0; i < n; ++i) {
        pts[i].x -= ox;
        pts[i].y -= oy;
    }
    lv_obj_set_pos(line, ox, oy);
    lv_obj_set_size(line, static_cast<int>(maxx - minx) + 2 * pad + 1, static_cast<int>(maxy - miny) + 2 * pad + 1);
    lv_obj_set_style_line_width(line, stroke, 0);
    lv_line_set_points(line, pts, n);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_HIDDEN);
}

void EyeRenderer::LayoutGlyph(EyeObjs& o, const Face& face, bool mirror, int cx, int cy, float scale) {
    float R = 56.0f * theme_.size * scale;
    float pulse = 1.0f + 0.07f * std::sin(time_s_ * 8.0f);
    lv_point_precise_t* p = o.pts;
    int n = 0;
    int stroke = std::max(6, static_cast<int>(13 * theme_.size));
    auto put = [&](float x, float y) {
        p[n].x = cx + x;
        p[n].y = cy + y;
        ++n;
    };
    switch (face.glyph) {
        case Glyph::Spiral: {
            // Archimedean spiral that spins (the "vortex" when shaken) and breathes.
            const int pts = kMaxGlyphPts;
            float rot = time_s_ * 9.0f;
            float r_max = R * (1.0f + 0.06f * std::sin(time_s_ * 5.0f));
            for (int i = 0; i < pts; ++i) {
                float t = static_cast<float>(i) / (pts - 1);
                float th = t * 2.6f * 2.0f * kPi + rot;
                float r = r_max * (0.06f + 0.94f * t);
                put(r * std::cos(th), r * std::sin(th));
            }
            stroke = std::max(5, static_cast<int>(10 * theme_.size));
            break;
        }
        case Glyph::Chevron: {  // > <
            float s = mirror ? -1.0f : 1.0f;
            put(-0.5f * R * s, -0.55f * R);
            put(0.5f * R * s, 0.0f);
            put(-0.5f * R * s, 0.55f * R);
            stroke = std::max(7, static_cast<int>(16 * theme_.size));
            break;
        }
        case Glyph::Star: {
            float rr = R * pulse;
            float spin = std::sin(time_s_ * 3.0f) * 0.15f;
            for (int i = 0; i <= 10; ++i) {
                float a = -kPi / 2 + spin + i * kPi / 5;
                float r = (i % 2) ? rr * 0.45f : rr;
                put(r * std::cos(a), r * std::sin(a));
            }
            break;
        }
        case Glyph::Heart: {
            float k = R * pulse / 17.0f;
            const int pts = 40;
            for (int i = 0; i <= pts; ++i) {
                float t = 2.0f * kPi * i / pts;
                float x = 16.0f * std::pow(std::sin(t), 3.0f);
                float y = -(13.0f * std::cos(t) - 5.0f * std::cos(2 * t) - 2.0f * std::cos(3 * t) - std::cos(4 * t));
                put(x * k, (y + 2.0f) * k);
            }
            break;
        }
        case Glyph::Cross: {  // x x, retracing through the centre
            float a = 0.5f * R;
            put(-a, -a);
            put(a, a);
            put(0, 0);
            put(a, -a);
            put(-a, a);
            stroke = std::max(7, static_cast<int>(15 * theme_.size));
            break;
        }
        case Glyph::None:
            lv_obj_add_flag(o.glyph, LV_OBJ_FLAG_HIDDEN);
            return;
    }
    SetPolyline(o.glyph, p, n, stroke);
}

void EyeRenderer::LayoutExtras(EyeObjs& o, const Face& face, bool mirror, int cx, int cy, int w, int h) {
    float sz = theme_.size;
    float outer = mirror ? 1.0f : -1.0f;
    if (face.blush) {
        int bw = static_cast<int>(58 * sz), bh = static_cast<int>(22 * sz);
        lv_obj_remove_flag(o.blush, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.blush, bw, bh);
        lv_obj_set_pos(o.blush, cx + static_cast<int>(outer * w * 0.25f) - bw / 2, cy + h / 2 + static_cast<int>(4 * sz));
    } else {
        lv_obj_add_flag(o.blush, LV_OBJ_FLAG_HIDDEN);
    }
    if (face.tears) {
        // A drop wells up at the outer corner, falls and fades; the eyes are out of phase.
        float phase = std::fmod(time_s_ * 0.9f + (mirror ? 0.5f : 0.0f), 1.0f);
        int tw = static_cast<int>(16 * sz), th = static_cast<int>(22 * sz);
        int x = cx + static_cast<int>(outer * w * 0.32f) - tw / 2;
        int y = cy + h / 2 - static_cast<int>(18 * sz) + static_cast<int>(phase * phase * 110 * sz);
        lv_obj_remove_flag(o.tear, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(o.tear, tw, th);
        lv_obj_set_pos(o.tear, x, y);
        lv_obj_set_style_bg_opa(o.tear, static_cast<lv_opa_t>(230 * (1.0f - phase)), 0);
    } else {
        lv_obj_add_flag(o.tear, LV_OBJ_FLAG_HIDDEN);
    }
}

void EyeRenderer::LayoutMouth(const MouthShape& m, int cx, int cy) {
    float sz = theme_.size;
    float a = kMouthHalfW * sz * theme_.mouth_width * m.w;
    if (m.open > 0.08f) {
        // Open: a filled shape. Smiling -> clip an ellipse to its lower half ("D" grin).
        lv_obj_add_flag(mouth_line_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(mouth_box_, LV_OBJ_FLAG_HIDDEN);
        int oh = std::max(6, static_cast<int>(60 * sz * m.open));
        if (m.curve > 0.05f) {
            int bw = static_cast<int>(2 * a);
            lv_obj_set_size(mouth_box_, bw, oh);
            lv_obj_set_pos(mouth_box_, cx - bw / 2, cy - oh / 3);
            lv_obj_set_size(mouth_fill_, bw, oh * 2);
            lv_obj_set_pos(mouth_fill_, 0, -oh);
        } else {
            int bw = std::max(oh * 3 / 4, static_cast<int>(1.4f * a));
            lv_obj_set_size(mouth_box_, bw, oh);
            lv_obj_set_pos(mouth_box_, cx - bw / 2, cy - oh / 2);
            lv_obj_set_size(mouth_fill_, bw, oh);
            lv_obj_set_pos(mouth_fill_, 0, 0);
        }
        return;
    }
    lv_obj_add_flag(mouth_box_, LV_OBJ_FLAG_HIDDEN);
    float k = 26.0f * sz;
    for (int i = 0; i < kMouthPts; ++i) {
        float u = -1.0f + 2.0f * i / (kMouthPts - 1);
        float y = m.curve * k * (1.0f - u * u);
        if (m.cat) {
            float v = 2.0f * std::fabs(u) - 1.0f;
            y = 0.45f * k * (1.0f - v * v) * (m.curve >= 0 ? 1.0f : -1.0f);
        }
        y += m.wave * 7.0f * sz * std::sin(u * 3.0f * kPi + time_s_ * 8.0f);
        y -= m.tilt * 12.0f * sz * u;
        mouth_pts_[i].x = cx + a * u;
        mouth_pts_[i].y = cy + y;
    }
    SetPolyline(mouth_line_, mouth_pts_, kMouthPts, std::max(3, static_cast<int>(theme_.mouth_thickness * sz)));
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
