#include "accessories.h"

#include <algorithm>
#include <cmath>

#include "ribbon.h"

namespace pet {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kEdgeMargin = 4.0f;

class Builder {
public:
    explicit Builder(AccessoryParts* out) : out_(out) {}

    AccPart* Add(AccKind kind, AccPaint paint) {
        if (out_->count >= AccessoryParts::kMax) return nullptr;
        AccPart& p = out_->parts[out_->count++];
        p = AccPart{};
        p.kind = kind;
        p.paint = paint;
        return &p;
    }
    void Tri(AccPoint a, AccPoint b, AccPoint c, AccPaint paint) {
        if (AccPart* p = Add(AccKind::Tri, paint)) {
            p->p[0] = a;
            p->p[1] = b;
            p->p[2] = c;
        }
    }
    void Circle(AccPoint c, float r, AccPaint paint, uint8_t opa = 255) {
        if (AccPart* p = Add(AccKind::Circle, paint)) {
            p->p[0] = c;
            p->r = r;
            p->opa = opa;
        }
    }
    void Rect(float x1, float y1, float x2, float y2, float radius, AccPaint paint, uint8_t opa = 255) {
        if (AccPart* p = Add(AccKind::Rect, paint)) {
            p->p[0] = {x1, y1};
            p->p[1] = {x2, y2};
            p->r = radius;
            p->opa = opa;
        }
    }
    void Ring(float x1, float y1, float x2, float y2, float radius, float width, AccPaint paint) {
        if (AccPart* p = Add(AccKind::Ring, paint)) {
            p->p[0] = {x1, y1};
            p->p[1] = {x2, y2};
            p->r = radius;
            p->w = width;
        }
    }
    void Line(AccPoint a, AccPoint b, float width, AccPaint paint) {
        if (AccPart* p = Add(AccKind::Line, paint)) {
            p->p[0] = a;
            p->p[1] = b;
            p->w = width;
        }
    }

private:
    AccessoryParts* out_;
};

// Maps a local frame (unit = k px, rotated by deg about the origin) to screen coordinates.
struct Frame {
    float ox, oy, k, c, s;
    Frame(float x, float y, float scale, float deg)
        : ox(x), oy(y), k(scale), c(std::cos(deg * kPi / 180)), s(std::sin(deg * kPi / 180)) {}
    AccPoint operator()(float u, float v) const { return {ox + (u * c - v * s) * k, oy + (u * s + v * c) * k}; }
};

// A paper party hat, tilted, with dots and a pom-pom. Base centre at the origin.
void Hat(Builder& b, const Frame& f) {
    b.Tri(f(-46, 0), f(0, -104), f(0, 0), AccPaint::AccentLit);
    b.Tri(f(0, -104), f(46, 0), f(0, 0), AccPaint::AccentMid);
    b.Circle(f(-14, -26), 7 * f.k, AccPaint::EyeLit);
    b.Circle(f(14, -44), 6 * f.k, AccPaint::EyeLit);
    b.Circle(f(-4, -66), 5 * f.k, AccPaint::EyeLit);
    b.Line(f(-46, 0), f(46, 0), 9 * f.k, AccPaint::AccentShadow);
    b.Circle(f(0, -106), 13 * f.k, AccPaint::Light);
}

// A three-point crown with round jewels. Base centre at the origin.
void Crown(Builder& b, const Frame& f) {
    b.Rect(f(-52, -24).x, f(-52, -24).y, f(52, 0).x, f(52, 0).y, 4 * f.k, AccPaint::AccentMid);
    b.Tri(f(-52, -20), f(-44, -70), f(-18, -20), AccPaint::AccentLit);
    b.Tri(f(-22, -20), f(0, -82), f(22, -20), AccPaint::AccentLit);
    b.Tri(f(18, -20), f(44, -70), f(52, -20), AccPaint::AccentMid);
    for (float x : {-44.0f, 0.0f, 44.0f}) b.Circle(f(x, x == 0 ? -86 : -74), 7 * f.k, AccPaint::Light);
    for (float x : {-28.0f, 0.0f, 28.0f}) b.Circle(f(x, -12), 6 * f.k, AccPaint::EyeLit);
}

// One pointed ear; the base centre at the origin, leaning outwards (side -1 left, 1 right).
void Ear(Builder& b, const Frame& f, float side) {
    b.Tri(f(-34 * side, 4), f(18 * side, -78), f(40 * side, 4), side < 0 ? AccPaint::EyeLit : AccPaint::EyeMid);
    b.Tri(f(-16 * side, 0), f(16 * side, -54), f(26 * side, 0), AccPaint::AccentLit);
}

// A springy antenna with a glowing ball. Base at the origin.
void Antenna(Builder& b, const Frame& f) {
    b.Line(f(0, 0), f(8, -40), 7 * f.k, AccPaint::EyeMid);
    b.Line(f(8, -40), f(0, -72), 7 * f.k, AccPaint::EyeMid);
    b.Circle(f(0, -86), 16 * f.k, AccPaint::AccentLit);
    b.Circle(f(-5, -91), 5 * f.k, AccPaint::Light);
    b.Rect(f(-14, -6).x, f(-14, -6).y, f(14, 6).x, f(14, 6).y, 6 * f.k, AccPaint::EyeMid);
}

// The ribbon bow (core/ribbon), in a box whose bottom centre is the origin.
void Bow(Builder& b, const Frame& f) {
    const float w = 176, h = 118;
    RibbonShape r = MakeRibbon(w, h, 16.0f);
    auto at = [&](RibbonPoint p) { return f(p.x - w / 2, p.y - h); };
    auto paint = [](RibbonShade s) {
        return s == RibbonShade::Lit ? AccPaint::AccentLit : s == RibbonShade::Mid ? AccPaint::AccentMid : AccPaint::AccentShadow;
    };
    for (const RibbonPart& p : r.parts) {
        if (p.circle) b.Circle(at(p.p[0]), p.r * f.k, paint(p.shade));
        else b.Tri(at(p.p[0]), at(p.p[1]), at(p.p[2]), paint(p.shade));
    }
}

void Build(Accessory a, const FaceAnchors& fa, float k, float shift, AccessoryParts* out) {
    Builder b(out);
    float sz = fa.size * k;
    float top = fa.cy - fa.eye_h / 2 + shift;  // the top of the eyes
    float lx = fa.cx - fa.spacing, rx = fa.cx + fa.spacing;
    // Side accessories slide inwards as well as down (eyes set wide reach the edge).
    float in = std::min(shift, fa.spacing);
    float slx = lx + in, srx = rx - in;
    switch (a) {
        case kAccHat:
            Hat(b, Frame(fa.cx - fa.spacing * 0.35f, top + 10 * sz, sz, -14));
            break;
        case kAccCrown:
            Crown(b, Frame(fa.cx, top + 8 * sz, sz, 0));
            break;
        case kAccCatEars:
            Ear(b, Frame(slx - fa.eye_w * 0.08f, top + 6 * sz, sz, -10), -1);
            Ear(b, Frame(srx + fa.eye_w * 0.08f, top + 6 * sz, sz, 10), 1);
            break;
        case kAccAntenna:
            Antenna(b, Frame(fa.cx, top + 4 * sz, sz, 0));
            break;
        case kAccBow:
            Bow(b, Frame(srx - 4 * sz, top + 22 * sz, sz, 0));
            break;
        case kAccGlasses: {
            float pad = 12 * sz;
            float hw = fa.eye_w / 2 + pad, hh = fa.eye_h / 2 + pad;
            float stroke = 9 * sz;
            float rad = std::min(hw, hh) * 0.55f;
            for (float x : {lx, rx}) {
                b.Ring(x - hw, fa.cy - hh, x + hw, fa.cy + hh, rad, stroke, AccPaint::AccentLit);
            }
            float gap_y = fa.cy - fa.eye_h * 0.12f;
            b.Line({lx + hw - stroke / 2, gap_y}, {rx - hw + stroke / 2, gap_y}, stroke, AccPaint::AccentLit);
            b.Line({lx - hw + stroke / 2, gap_y - 8 * sz}, {lx - hw - 26 * sz, gap_y - 16 * sz}, stroke, AccPaint::AccentMid);
            b.Line({rx + hw - stroke / 2, gap_y - 8 * sz}, {rx + hw + 26 * sz, gap_y - 16 * sz}, stroke, AccPaint::AccentMid);
            break;
        }
        case kAccCheeks:
            for (float side : {-1.0f, 1.0f}) {
                float x = fa.cx + side * (fa.spacing + fa.eye_w * 0.18f);
                float y = fa.cy + fa.eye_h / 2 + 18 * sz;
                b.Rect(x - 30 * sz, y - 11 * sz, x + 30 * sz, y + 11 * sz, 11 * sz, AccPaint::AccentLit, 190);
            }
            break;
        case kAccFreckles:
            for (float side : {-1.0f, 1.0f}) {
                float x = fa.cx + side * (fa.spacing + fa.eye_w * 0.12f);
                float y = fa.cy + fa.eye_h / 2 + 16 * sz;
                const float dots[3][2] = {{-14, 0}, {0, 7}, {14, -1}};
                for (const auto& d : dots) b.Circle({x + d[0] * sz, y + d[1] * sz}, 4 * sz, AccPaint::EyeMid, 220);
            }
            break;
    }
}

// Every part, moved anywhere within ±move, stays inside the round screen: each point (or
// circle, or the corners of a box, grown by the stroke) at its farthest offset.
bool Fits(const AccessoryParts& a, const FaceAnchors& f) {
    float lim = f.screen_r - kEdgeMargin;
    auto in = [&](float x, float y, float pad) {
        float dx = std::fabs(x - f.screen_cx) + f.move_x, dy = std::fabs(y - f.screen_cy) + f.move_y;
        return std::sqrt(dx * dx + dy * dy) + pad <= lim;
    };
    for (int i = 0; i < a.count; ++i) {
        const AccPart& p = a.parts[i];
        switch (p.kind) {
            case AccKind::Tri:
                for (const AccPoint& q : p.p) if (!in(q.x, q.y, 0)) return false;
                break;
            case AccKind::Circle:
                if (!in(p.p[0].x, p.p[0].y, p.r)) return false;
                break;
            case AccKind::Rect:
            case AccKind::Ring:
                for (float x : {p.p[0].x, p.p[1].x})
                    for (float y : {p.p[0].y, p.p[1].y}) if (!in(x, y, p.w / 2)) return false;
                break;
            case AccKind::Line:
                if (!in(p.p[0].x, p.p[0].y, p.w / 2) || !in(p.p[1].x, p.p[1].y, p.w / 2)) return false;
                break;
        }
    }
    return true;
}

}  // namespace

bool AccessoryOnFace(Accessory a) { return a == kAccGlasses || a == kAccCheeks || a == kAccFreckles; }

void AccessoryBounds(const AccPart* parts, int n, float* x1, float* y1, float* x2, float* y2) {
    *x1 = *y1 = 1e9f;
    *x2 = *y2 = -1e9f;
    auto grow = [&](float x, float y, float pad) {
        *x1 = std::min(*x1, x - pad);
        *y1 = std::min(*y1, y - pad);
        *x2 = std::max(*x2, x + pad);
        *y2 = std::max(*y2, y + pad);
    };
    for (int i = 0; i < n; ++i) {
        const AccPart& p = parts[i];
        switch (p.kind) {
            case AccKind::Tri:
                for (const AccPoint& q : p.p) grow(q.x, q.y, 1);
                break;
            case AccKind::Circle:
                grow(p.p[0].x, p.p[0].y, p.r + 1);
                break;
            case AccKind::Rect:
            case AccKind::Ring:
                grow(p.p[0].x, p.p[0].y, 1);
                grow(p.p[1].x, p.p[1].y, 1);
                break;
            case AccKind::Line:
                grow(p.p[0].x, p.p[0].y, p.w / 2 + 1);
                grow(p.p[1].x, p.p[1].y, p.w / 2 + 1);
                break;
        }
    }
}

void MakeAccessory(Accessory a, const FaceAnchors& f, AccessoryParts* outp) {
    AccessoryParts& out = *outp;
    out.count = 0;
    // Front accessories sit on the eyes and move with them; the screen edge clips them as
    // it clips the eyes.
    if (AccessoryOnFace(a)) {
        Build(a, f, 1.0f, 0, &out);
        return;
    }
    // Head accessories: shrink a little and slide down (and in) a little first, so they
    // keep their size; only then shrink further and slide onto the eyes (big eyes near the
    // top edge).
    for (float k_min : {0.8f, 0.45f}) {
        for (float shift = 0; shift <= (k_min > 0.5f ? 40 : 200); shift += 8) {
            for (float k = 1.0f; k >= k_min; k *= 0.95f) {
                out.count = 0;
                Build(a, f, k, shift, &out);
                if (Fits(out, f)) return;
            }
        }
    }
    out.count = 0;  // never reached for the theme ranges (host-tested)
}

}  // namespace pet
