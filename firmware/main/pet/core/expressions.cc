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
    return f;
}();

constexpr std::array<const char*, static_cast<size_t>(Expression::kCount)> kNames = {
    "neutral", "happy", "joy", "sad", "angry", "surprised", "sleepy", "asleep",
    "love", "dizzy", "confused", "thinking", "wink", "scared", "bored",
};

struct Alias {
    std::string_view name;
    Expression expr;
};

// xiaozhi's emotion vocabulary (what the LLM sends) plus a few common synonyms.
constexpr Alias kAliases[] = {
    {"laughing", Expression::Joy},     {"funny", Expression::Joy},
    {"silly", Expression::Joy},        {"crying", Expression::Sad},
    {"loving", Expression::Love},      {"kissy", Expression::Love},
    {"embarrassed", Expression::Love}, {"shocked", Expression::Surprised},
    {"winking", Expression::Wink},     {"cool", Expression::Bored},
    {"relaxed", Expression::Happy},    {"delicious", Expression::Happy},
    {"confident", Expression::Happy},  {"sleeping", Expression::Asleep},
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

float ApproachFactor(float dt, float speed) {
    if (dt <= 0.0f) return 0.0f;
    return 1.0f - std::exp(-dt * speed);
}

}  // namespace pet
