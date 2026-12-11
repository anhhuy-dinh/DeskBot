// Procedural accessories a face can wear (theme option). Pure geometry, host-testable:
// the eye renderer draws the parts with LVGL. Original shapes, no bitmaps.
#pragma once

#include <array>
#include <cstdint>

#include "themes.h"

namespace pet {

struct AccPoint {
    float x = 0, y = 0;
};

enum class AccKind : uint8_t {
    Tri,     // p[0..2]
    Circle,  // centre p[0], radius r
    Rect,    // filled, corners p[0] (top left) and p[1], corner radius r
    Ring,    // a Rect outline, stroke width w
    Line,    // p[0] to p[1], round ends, width w
};

// Colours come from the theme; light falls from the top left as on the eyes.
enum class AccPaint : uint8_t { AccentLit, AccentMid, AccentShadow, EyeLit, EyeMid, Light };

struct AccPart {
    AccKind kind = AccKind::Tri;
    AccPaint paint = AccPaint::AccentLit;
    uint8_t opa = 255;
    AccPoint p[3];
    float r = 0, w = 0;
};

// Where the face is, at rest (gaze centred, no motion), in screen pixels.
struct FaceAnchors {
    float cx = 233, cy = 209;       // face centre (between the eyes)
    float spacing = 98;             // eye centre to face centre
    float eye_w = 118, eye_h = 150; // resting eye size
    float size = 1.0f;              // theme size, scales the accessories
    // The round screen, and how far the face usually moves each way (saccades, bounce,
    // talk). A long look to the far edge may clip a hat a little, as it clips the eyes.
    float screen_cx = 233, screen_cy = 233, screen_r = 233;
    float move_x = 24, move_y = 16;
};

struct AccessoryParts {
    static constexpr int kMax = 24;
    std::array<AccPart, kMax> parts{};
    int count = 0;
};

// Worn on the head (hat, crown, cat ears, antenna, bow) or on the face, following the
// eyes (glasses,
// cheeks, freckles).
bool AccessoryOnFace(Accessory a);

// The accessory's parts in screen coordinates for the resting face. A head accessory is
// shrunk (and if needed slid down onto the eyes) until every part stays inside the round
// screen wherever the face moves within move_x/move_y. Front ones follow the eyes as is.
// Writes into *out (the renderer keeps it in PSRAM, off the small task stack).
void MakeAccessory(Accessory a, const FaceAnchors& f, AccessoryParts* out);
inline AccessoryParts MakeAccessory(Accessory a, const FaceAnchors& f) {
    AccessoryParts out;
    MakeAccessory(a, f, &out);
    return out;
}

// Bounding box of parts (with stroke widths), for sizing a draw object.
void AccessoryBounds(const AccPart* parts, int n, float* x1, float* y1, float* x2, float* y2);

}  // namespace pet
