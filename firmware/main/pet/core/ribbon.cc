#include "ribbon.h"

#include <cmath>

namespace pet {
namespace {

constexpr float kPi = 3.14159265f;

// Bow space: u across (-1..1), v down (-0.5 at the loop tips .. 0.86 at the tails).
struct Frame {
    float cx, cy, s, cosv, sinv;
    RibbonPoint operator()(float u, float v) const {
        float x = u * s, y = v * s;
        return {cx + x * cosv - y * sinv, cy + x * sinv + y * cosv};
    }
};

RibbonPart Tri(RibbonPoint a, RibbonPoint b, RibbonPoint c, RibbonShade shade) {
    RibbonPart p;
    p.p[0] = a;
    p.p[1] = b;
    p.p[2] = c;
    p.shade = shade;
    return p;
}

RibbonPart Circle(RibbonPoint c, float r, RibbonShade shade) {
    RibbonPart p;
    p.circle = true;
    p.p[0] = c;
    p.r = r;
    p.shade = shade;
    return p;
}

}  // namespace

RibbonShape MakeRibbon(float w, float h, float tilt_deg) {
    RibbonShape out;
    float a = tilt_deg * kPi / 180.0f;
    // The bow is about 2 wide and 1.4 tall in bow space; the 0.72 margin keeps it
    // inside the box when tilted.
    float s = std::fmin(w / 2.0f, h / 1.4f) * 0.72f;
    Frame f{w / 2.0f, h * 0.44f, s, std::cos(a), std::sin(a)};

    int i = 0;
    // Tails: two ribbon ends hanging from the knot, each cut with a V notch.
    for (int side = -1; side <= 1; side += 2) {
        float sx = static_cast<float>(side);
        RibbonPoint top_in = f(0.0f, 0.06f), top_out = f(0.30f * sx, 0.0f);
        RibbonPoint end_out = f(0.60f * sx, 0.84f), notch = f(0.40f * sx, 0.66f);
        RibbonPoint end_in = f(0.18f * sx, 0.82f);
        // The tail outline top_in > top_out > end_out > notch > end_in, as a fan.
        out.parts[i++] = Tri(top_in, top_out, end_out, RibbonShade::Mid);
        out.parts[i++] = Tri(top_in, end_out, notch, RibbonShade::Mid);
        out.parts[i++] = Tri(top_in, notch, end_in, side < 0 ? RibbonShade::Mid : RibbonShade::Shadow);
    }
    // Loops: pointed outer corners...
    for (int side = -1; side <= 1; side += 2) {
        float sx = static_cast<float>(side);
        out.parts[i++] = Tri(f(0.0f, 0.0f), f(0.94f * sx, -0.50f), f(0.94f * sx, 0.42f),
                             side < 0 ? RibbonShade::Lit : RibbonShade::Mid);
    }
    // ...rounded by a bulge...
    out.parts[i++] = Circle(f(-0.60f, -0.04f), 0.40f * s, RibbonShade::Lit);
    out.parts[i++] = Circle(f(0.60f, -0.04f), 0.40f * s, RibbonShade::Mid);
    // ...with a darker fold where each loop goes into the knot.
    for (int side = -1; side <= 1; side += 2) {
        float sx = static_cast<float>(side);
        out.parts[i++] = Tri(f(0.0f, 0.0f), f(0.46f * sx, -0.18f), f(0.46f * sx, 0.20f), RibbonShade::Shadow);
    }
    // The knot.
    out.parts[i++] = Circle(f(0.0f, 0.0f), 0.22f * s, RibbonShade::Lit);
    return out;
}

}  // namespace pet
