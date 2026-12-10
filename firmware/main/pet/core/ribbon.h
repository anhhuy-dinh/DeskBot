// A procedural ribbon bow (theme accessory). Pure geometry, host-testable: the eye
// renderer turns it into LVGL triangles and circles. Original shape, no bitmaps.
#pragma once

#include <array>

namespace pet {

struct RibbonPoint {
    float x = 0, y = 0;
};

// Shade of a part: the light comes from the top left, as on the eyes.
enum class RibbonShade { Lit, Mid, Shadow };

// One filled part: a triangle (p[0..2]) or a circle (p[0] centre, r radius).
struct RibbonPart {
    bool circle = false;
    RibbonPoint p[3];
    float r = 0;
    RibbonShade shade = RibbonShade::Lit;
};

// Parts in draw order: tails, loops, loop ends, inner folds, knot.
struct RibbonShape {
    static constexpr int kParts = 13;
    std::array<RibbonPart, kParts> parts{};
};

// A bow in a box of w x h px (local coordinates, 0,0 top left), tilted by tilt_deg
// (positive = clockwise). Every part stays inside the box for |tilt_deg| <= 25.
RibbonShape MakeRibbon(float w, float h, float tilt_deg);

}  // namespace pet
