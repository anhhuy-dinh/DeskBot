#include "expressions.h"

#include <array>
#include <cmath>

namespace pet {
namespace {

constexpr EyeShape kNeutral{};

constexpr EyeShape Shape(float w, float h, float radius, float top_lid, float top_tilt,
                         float bottom_lid, float dy) {
    return EyeShape{w, h, radius, top_lid, top_tilt, bottom_lid, dy};
}

constexpr Face Sym(EyeShape s) { return Face{s, s}; }

constexpr MouthShape M(float w, float curve, float open = 0, float wave = 0, float tilt = 0,
                       bool cat = false) {
    return MouthShape{w, curve, open, wave, tilt, cat};
}

constexpr std::array<Face, static_cast<size_t>(Expression::kCount)> kFaces = [] {
    std::array<Face, static_cast<size_t>(Expression::kCount)> f{};
    f[(int)Expression::Neutral] = Sym(kNeutral);

    // Smile: the bottom lid pushes up into a "^" arc.
    f[(int)Expression::Happy] = Sym(Shape(1.05f, 0.95f, 0.5f, 0.0f, 0, 0.45f, -0.05f));
    f[(int)Expression::Joy] = Sym(Shape(1.1f, 0.9f, 0.5f, 0.0f, 0, 0.62f, -0.08f));
    f[(int)Expression::Joy].motion = Motion::Bounce;

    f[(int)Expression::Sad] = Sym(Shape(0.95f, 0.85f, 0.45f, 0.35f, -18, 0, 0.12f));
    f[(int)Expression::Sad].gaze_y = 0.5f;

    f[(int)Expression::Angry] = Sym(Shape(1.0f, 0.85f, 0.35f, 0.42f, 22, 0.08f, 0.02f));

    f[(int)Expression::Surprised] = Sym(Shape(1.12f, 1.2f, 0.5f, 0, 0, 0, -0.06f));
    f[(int)Expression::Surprised].allow_saccades = false;

    f[(int)Expression::Sleepy] = Sym(Shape(1.0f, 0.9f, 0.45f, 0.55f, -4, 0.05f, 0.08f));
    f[(int)Expression::Sleepy].glint = false;
    f[(int)Expression::Sleepy].motion = Motion::Float;

    f[(int)Expression::Asleep] = Sym(Shape(1.05f, 0.9f, 0.5f, 0.93f, 0, 0.0f, 0.15f));
    f[(int)Expression::Asleep].glint = false;
    f[(int)Expression::Asleep].allow_saccades = false;
    f[(int)Expression::Asleep].allow_blink = false;
    f[(int)Expression::Asleep].motion = Motion::Float;

    f[(int)Expression::Love] = Sym(Shape(1.1f, 1.0f, 0.5f, 0, 0, 0.5f, -0.04f));
    f[(int)Expression::Love].use_accent = true;
    f[(int)Expression::Love].motion = Motion::Bounce;

    f[(int)Expression::Dizzy] = Sym(Shape(0.8f, 0.8f, 0.5f, 0, 0, 0, 0));
    f[(int)Expression::Dizzy].motion = Motion::Spin;
    f[(int)Expression::Dizzy].allow_saccades = false;
    f[(int)Expression::Dizzy].glint = false;

    // Asymmetric: one eyebrow raised.
    f[(int)Expression::Confused] =
        Face{Shape(0.9f, 0.8f, 0.45f, 0.25f, 10, 0, 0.05f), Shape(1.08f, 1.12f, 0.5f, 0, 0, 0, -0.08f)};

    f[(int)Expression::Thinking] = Sym(Shape(0.95f, 0.9f, 0.45f, 0.2f, -6, 0.1f, 0));
    f[(int)Expression::Thinking].gaze_x = 0.7f;
    f[(int)Expression::Thinking].gaze_y = -0.6f;
    f[(int)Expression::Thinking].allow_saccades = false;

    f[(int)Expression::Wink] =
        Face{Shape(1.05f, 0.95f, 0.5f, 0, 0, 0.45f, -0.05f), Shape(1.05f, 0.9f, 0.5f, 0.55f, 0, 0.45f, 0)};
    f[(int)Expression::Wink].allow_blink = false;

    f[(int)Expression::Scared] = Sym(Shape(0.8f, 1.1f, 0.5f, 0.1f, -10, 0, 0));
    f[(int)Expression::Scared].motion = Motion::Shiver;

    f[(int)Expression::Bored] = Sym(Shape(1.05f, 0.8f, 0.4f, 0.5f, 0, 0.12f, 0.05f));
    f[(int)Expression::Bored].glint = false;

    // ---- mouths for the original set
    f[(int)Expression::Neutral].mouth = M(0.75f, 0.15f);
    f[(int)Expression::Happy].mouth = M(1.0f, 0.7f);
    f[(int)Expression::Joy].mouth = M(1.0f, 0.9f, 0.6f);
    f[(int)Expression::Sad].mouth = M(0.8f, -0.6f);
    f[(int)Expression::Angry].mouth = M(0.9f, -0.5f, 0, 0.25f);
    f[(int)Expression::Surprised].mouth = M(0.45f, -0.1f, 0.7f);
    f[(int)Expression::Sleepy].mouth = M(0.5f, 0.0f);
    f[(int)Expression::Asleep].mouth = M(0.3f, -0.1f, 0.3f);
    f[(int)Expression::Love].mouth = M(0.8f, 0.6f, 0, 0, 0, true);
    f[(int)Expression::Dizzy].mouth = M(1.0f, 0.0f, 0, 1.0f);
    f[(int)Expression::Confused].mouth = M(0.7f, -0.2f, 0, 0.5f, -0.4f);
    f[(int)Expression::Thinking].mouth = M(0.45f, -0.1f, 0, 0, 0.5f);
    f[(int)Expression::Wink].mouth = M(0.8f, 0.7f, 0, 0, 0, true);
    f[(int)Expression::Scared].mouth = M(0.9f, -0.3f, 0, 0.8f);
    f[(int)Expression::Bored].mouth = M(0.7f, -0.05f);

    // ---- new expressions
    f[(int)Expression::Laugh] = Sym(Shape(1.0f, 0.9f, 0.5f, 0, 0, 0, -0.05f));
    f[(int)Expression::Laugh].glyph = Glyph::Chevron;
    f[(int)Expression::Laugh].motion = Motion::Bounce;
    f[(int)Expression::Laugh].allow_saccades = false;
    f[(int)Expression::Laugh].allow_blink = false;
    f[(int)Expression::Laugh].mouth = M(1.05f, 1.0f, 0.9f);

    f[(int)Expression::Starstruck] = Sym(Shape(1.1f, 1.0f, 0.5f, 0, 0, 0, -0.04f));
    f[(int)Expression::Starstruck].glyph = Glyph::Star;
    f[(int)Expression::Starstruck].use_accent = true;
    f[(int)Expression::Starstruck].motion = Motion::Bounce;
    f[(int)Expression::Starstruck].allow_blink = false;
    f[(int)Expression::Starstruck].mouth = M(0.9f, 0.8f, 0.6f);

    f[(int)Expression::HeartEyes] = Sym(Shape(1.1f, 1.0f, 0.5f, 0, 0, 0, -0.04f));
    f[(int)Expression::HeartEyes].glyph = Glyph::Heart;
    f[(int)Expression::HeartEyes].use_accent = true;
    f[(int)Expression::HeartEyes].motion = Motion::Float;
    f[(int)Expression::HeartEyes].allow_blink = false;
    f[(int)Expression::HeartEyes].blush = true;
    f[(int)Expression::HeartEyes].mouth = M(0.8f, 0.7f, 0, 0, 0, true);

    f[(int)Expression::KnockedOut] = Sym(Shape(0.9f, 0.9f, 0.5f, 0, 0, 0, 0));
    f[(int)Expression::KnockedOut].glyph = Glyph::Cross;
    f[(int)Expression::KnockedOut].allow_saccades = false;
    f[(int)Expression::KnockedOut].allow_blink = false;
    f[(int)Expression::KnockedOut].motion = Motion::Float;
    f[(int)Expression::KnockedOut].mouth = M(0.9f, -0.2f, 0, 0.7f);

    f[(int)Expression::Vortex] = Sym(Shape(1.0f, 1.0f, 0.5f, 0, 0, 0, 0));
    f[(int)Expression::Vortex].glyph = Glyph::Spiral;
    f[(int)Expression::Vortex].allow_saccades = false;
    f[(int)Expression::Vortex].allow_blink = false;
    f[(int)Expression::Vortex].mouth = M(1.0f, 0.0f, 0, 1.0f);

    f[(int)Expression::Smug] = Face{Shape(1.05f, 0.85f, 0.45f, 0.45f, 0, 0.12f, 0.02f),
                                    Shape(1.05f, 0.85f, 0.45f, 0.4f, -6, 0.12f, 0.02f)};
    f[(int)Expression::Smug].gaze_x = -0.6f;
    f[(int)Expression::Smug].mouth = M(0.6f, 0.4f, 0, 0, 0.7f);

    f[(int)Expression::Suspicious] = Face{Shape(1.0f, 0.8f, 0.4f, 0.5f, 6, 0.25f, 0.03f),
                                          Shape(1.0f, 0.9f, 0.45f, 0.2f, 0, 0.1f, 0)};
    f[(int)Expression::Suspicious].gaze_x = 0.8f;
    f[(int)Expression::Suspicious].allow_saccades = false;
    f[(int)Expression::Suspicious].mouth = M(0.5f, -0.15f, 0, 0, -0.4f);

    f[(int)Expression::Shy] = Sym(Shape(0.95f, 0.9f, 0.5f, 0.1f, -4, 0.35f, 0.05f));
    f[(int)Expression::Shy].gaze_x = -0.5f;
    f[(int)Expression::Shy].gaze_y = 0.6f;
    f[(int)Expression::Shy].blush = true;
    f[(int)Expression::Shy].mouth = M(0.4f, 0.4f);

    f[(int)Expression::Cry] = Sym(Shape(0.95f, 0.85f, 0.45f, 0.35f, -20, 0.1f, 0.1f));
    f[(int)Expression::Cry].gaze_y = 0.3f;
    f[(int)Expression::Cry].tears = true;
    f[(int)Expression::Cry].glint = true;
    f[(int)Expression::Cry].mouth = M(0.8f, -0.7f, 0, 0.6f);

    f[(int)Expression::Annoyed] = Sym(Shape(1.05f, 0.75f, 0.4f, 0.48f, 0, 0.18f, 0.03f));
    f[(int)Expression::Annoyed].allow_saccades = false;
    f[(int)Expression::Annoyed].glint = false;
    f[(int)Expression::Annoyed].mouth = M(0.7f, -0.1f);

    f[(int)Expression::Mischief] = Sym(Shape(1.0f, 0.85f, 0.4f, 0.3f, 14, 0.3f, 0));
    f[(int)Expression::Mischief].gaze_x = 0.5f;
    f[(int)Expression::Mischief].mouth = M(0.9f, 0.8f, 0, 0, 0.35f);

    f[(int)Expression::Yawn] = Sym(Shape(1.0f, 0.85f, 0.45f, 0.6f, -4, 0.25f, 0.06f));
    f[(int)Expression::Yawn].allow_blink = false;
    f[(int)Expression::Yawn].allow_saccades = false;
    f[(int)Expression::Yawn].glint = false;
    f[(int)Expression::Yawn].mouth = M(0.6f, -0.05f, 1.0f);
    return f;
}();

constexpr std::array<const char*, static_cast<size_t>(Expression::kCount)> kNames = {
    "neutral", "happy", "joy", "sad", "angry", "surprised", "sleepy", "asleep",
    "love", "dizzy", "confused", "thinking", "wink", "scared", "bored",
    "laugh", "starstruck", "heart_eyes", "knocked_out", "vortex", "smug", "suspicious",
    "shy", "cry", "annoyed", "mischief", "yawn",
};

struct Alias {
    std::string_view name;
    Expression expr;
};

// xiaozhi's emotion vocabulary (what the LLM sends) plus a few common synonyms.
constexpr Alias kAliases[] = {
    {"laughing", Expression::Laugh},   {"funny", Expression::Laugh},
    {"silly", Expression::Mischief},   {"crying", Expression::Cry},
    {"loving", Expression::HeartEyes}, {"kissy", Expression::Love},
    {"embarrassed", Expression::Shy},  {"shocked", Expression::Surprised},
    {"winking", Expression::Wink},     {"cool", Expression::Smug},
    {"relaxed", Expression::Happy},    {"delicious", Expression::Happy},
    {"confident", Expression::Smug},   {"sleeping", Expression::Asleep},
    {"excited", Expression::Starstruck}, {"dizzy_spin", Expression::Vortex},
    {"fearful", Expression::Scared},   {"disgusted", Expression::Angry},
    {"robot_2", Expression::Neutral},  {"idle", Expression::Neutral},
};

}  // namespace

const Face& FaceFor(Expression e) {
    auto i = static_cast<size_t>(e);
    return i < kFaces.size() ? kFaces[i] : kFaces[0];
}

const char* ExpressionName(Expression e) {
    auto i = static_cast<size_t>(e);
    return i < kNames.size() ? kNames[i] : kNames[0];
}

Expression ExpressionFromName(std::string_view name) {
    for (size_t i = 0; i < kNames.size(); ++i) {
        if (name == kNames[i]) return static_cast<Expression>(i);
    }
    for (const auto& a : kAliases) {
        if (name == a.name) return a.expr;
    }
    return Expression::Neutral;
}

EyeShape Lerp(const EyeShape& a, const EyeShape& b, float t) {
    auto mix = [t](float x, float y) { return x + (y - x) * t; };
    return EyeShape{mix(a.w, b.w),           mix(a.h, b.h),
                    mix(a.radius, b.radius), mix(a.top_lid, b.top_lid),
                    mix(a.top_tilt, b.top_tilt), mix(a.bottom_lid, b.bottom_lid),
                    mix(a.dy, b.dy)};
}

MouthShape Lerp(const MouthShape& a, const MouthShape& b, float t) {
    auto mix = [t](float x, float y) { return x + (y - x) * t; };
    return MouthShape{mix(a.w, b.w),       mix(a.curve, b.curve), mix(a.open, b.open),
                      mix(a.wave, b.wave), mix(a.tilt, b.tilt),   t < 0.5f ? a.cat : b.cat};
}

float ApproachFactor(float dt, float speed) {
    if (dt <= 0.0f) return 0.0f;
    return 1.0f - std::exp(-dt * speed);
}

}  // namespace pet
