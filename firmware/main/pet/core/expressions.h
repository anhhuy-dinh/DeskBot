// DeskBot face model: pure data + math, no ESP-IDF/LVGL dependencies (host-testable).
#pragma once

#include <cstdint>
#include <string_view>

namespace pet {

enum class Expression : uint8_t {
    Neutral,
    Happy,
    Joy,
    Sad,
    Angry,
    Surprised,
    Sleepy,
    Asleep,
    Love,
    Dizzy,
    Confused,
    Thinking,
    Wink,
    Scared,
    Bored,
    Laugh,       // > < eyes, big open grin
    Starstruck,  // star eyes
    HeartEyes,   // heart eyes
    KnockedOut,  // x x eyes
    Vortex,      // spinning spiral eyes (shaken)
    Smug,
    Suspicious,
    Shy,         // looks away, blushing
    Cry,         // sad with falling tears
    Annoyed,     // -_-
    Mischief,
    Yawn,
    kCount,
};

// Extra procedural motion layered on top of the eye shape.
enum class Motion : uint8_t { None, Bounce, Shiver, Spin, Float };

// Eyes can be replaced by a drawn symbol (outline strokes in the eye colour).
enum class Glyph : uint8_t { None, Spiral, Chevron, Star, Heart, Cross };

// Mouth below the eyes. A stroked curve when closed, a filled shape when open.
struct MouthShape {
    float w = 0.8f;      // width scale (1 = 84 px at theme size 1)
    float curve = 0.15f; // -1 frown .. +1 smile; when open, >0 gives a "D" grin, <=0 an "O"
    float open = 0.0f;   // 0 closed .. 1 wide open
    float wave = 0.0f;   // 0..1 wobbly squiggle (dizzy, scared)
    float tilt = 0.0f;   // -1..1 raises the right (+) or left (-) corner: smirk
    bool cat = false;    // "w" shaped mouth
};

// One eye. Sizes are relative to the theme's base eye size; lids are fractions of eye height.
struct EyeShape {
    float w = 1.0f;           // width scale
    float h = 1.0f;           // height scale
    float radius = 0.45f;     // corner radius as fraction of min(w, h) px (0.5 = pill/circle)
    float top_lid = 0.0f;     // 0..1 of eye height hidden from the top
    float top_tilt = 0.0f;    // degrees; positive lowers the INNER corner (angry), negative the outer (sad)
    float bottom_lid = 0.0f;  // 0..1 of eye height hidden by a rounded lid from below (smile)
    float dy = 0.0f;          // vertical offset, fraction of base eye height (negative = up)
};

struct Face {
    EyeShape left;
    EyeShape right;
    bool use_accent = false;  // draw with the theme accent colour (love, embarrassment)
    bool glint = true;        // little highlight sparkle
    Motion motion = Motion::None;
    float gaze_x = 0.0f;      // preferred gaze bias, -1..1 (Thinking looks up and to the side)
    float gaze_y = 0.0f;
    bool allow_saccades = true;
    bool allow_blink = true;
    Glyph glyph = Glyph::None;
    bool blush = false;
    bool tears = false;
    MouthShape mouth{};
};

const Face& FaceFor(Expression e);
const char* ExpressionName(Expression e);

// Maps xiaozhi/LLM emotion names ("happy", "crying", "loving", ...) and our own names to a
// face. Unknown names map to Neutral.
Expression ExpressionFromName(std::string_view name);

// Linear blend between two shapes, t in [0, 1].
EyeShape Lerp(const EyeShape& a, const EyeShape& b, float t);

MouthShape Lerp(const MouthShape& a, const MouthShape& b, float t);

// Frame-rate independent exponential approach factor: fraction of the remaining distance
// to cover in dt seconds when `speed` is the response rate (1/s).
float ApproachFactor(float dt, float speed);

}  // namespace pet
