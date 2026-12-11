// DeskBot's face on a canvas: a port of the firmware's renderer
// (firmware/main/pet: eye_renderer.cc, core/expressions.cc, core/accessories.cc,
// core/ribbon.cc, and DrawThemeIcon in pet_ui.cc). Used by the simulator (sim.js) and
// the face editor (make.js). Coordinates are the bot's: a 466 px round screen.
// Needs theme_code.js (window.DeskTheme). Own code, no dependencies.
(function () {
  "use strict";
  const T = window.DeskTheme;
  const W = 466, C = 233;
  const EYE_W = 118, EYE_H = 150;
  const FONT = '"Manrope", "Avenir Next", "Segoe UI", sans-serif';

  // ------------------------------------------------------------------ helpers
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const approach = (dt, speed) => (dt <= 0 ? 0 : 1 - Math.exp(-dt * speed));
  function rgb(hex) { return [(hex >> 16) & 255, (hex >> 8) & 255, hex & 255]; }
  function css(hex, a) {
    const [r, g, b] = rgb(hex);
    return a === undefined ? `rgb(${r},${g},${b})` : `rgba(${r},${g},${b},${a})`;
  }
  // lv_color_darken: mix towards black by lvl/255.
  function darken(hex, lvl) {
    const [r, g, b] = rgb(hex), k = (255 - lvl) / 255;
    return ((r * k) << 16) | ((g * k) << 8) | (b * k);
  }
  function rr(ctx, x, y, w, h, r) {
    r = Math.max(0, Math.min(r, w / 2, h / 2));
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.arcTo(x + w, y, x + w, y + h, r);
    ctx.arcTo(x + w, y + h, x, y + h, r);
    ctx.arcTo(x, y + h, x, y, r);
    ctx.arcTo(x, y, x + w, y, r);
    ctx.closePath();
  }
  function circle(ctx, x, y, r) { ctx.beginPath(); ctx.arc(x, y, Math.max(0, r), 0, Math.PI * 2); }

  // ------------------------------------------------------------------ faces (core/expressions.cc)
  const S = (w, h, radius, top, tilt, bottom, dy) => ({ w, h, radius, top, tilt, bottom, dy });
  const M = (w, curve, open, wave, tilt, cat) => ({ w, curve, open: open || 0, wave: wave || 0, tilt: tilt || 0, cat: !!cat });
  const N = S(1, 1, 0.45, 0, 0, 0, 0);
  function face(l, r, o) {
    return Object.assign({ left: l, right: r || l, accent: false, glint: true, motion: "", gx: 0, gy: 0,
      saccades: true, blink: true, glyph: "", blush: false, tears: false, mouth: M(0.8, 0.15) }, o || {});
  }
  const FACES = {
    neutral: face(N, null, { mouth: M(0.75, 0.15) }),
    happy: face(S(1.05, 0.95, 0.5, 0, 0, 0.45, -0.05), null, { mouth: M(1, 0.7) }),
    joy: face(S(1.1, 0.9, 0.5, 0, 0, 0.62, -0.08), null, { motion: "bounce", mouth: M(1, 0.9, 0.6) }),
    sad: face(S(0.95, 0.85, 0.45, 0.35, -18, 0, 0.12), null, { gy: 0.5, mouth: M(0.8, -0.6) }),
    angry: face(S(1, 0.85, 0.35, 0.42, 22, 0.08, 0.02), null, { mouth: M(0.9, -0.5, 0, 0.25) }),
    surprised: face(S(1.12, 1.2, 0.5, 0, 0, 0, -0.06), null, { saccades: false, mouth: M(0.45, -0.1, 0.7) }),
    sleepy: face(S(1, 0.9, 0.45, 0.55, -4, 0.05, 0.08), null, { glint: false, motion: "float", mouth: M(0.5, 0) }),
    asleep: face(S(1.05, 0.9, 0.5, 0.93, 0, 0, 0.15), null, { glint: false, saccades: false, blink: false, motion: "float", mouth: M(0.3, -0.1, 0.3) }),
    love: face(S(1.1, 1, 0.5, 0, 0, 0.5, -0.04), null, { accent: true, motion: "bounce", mouth: M(0.8, 0.6, 0, 0, 0, true) }),
    dizzy: face(S(0.8, 0.8, 0.5, 0, 0, 0, 0), null, { motion: "spin", saccades: false, glint: false, mouth: M(1, 0, 0, 1) }),
    confused: face(S(0.9, 0.8, 0.45, 0.25, 10, 0, 0.05), S(1.08, 1.12, 0.5, 0, 0, 0, -0.08), { mouth: M(0.7, -0.2, 0, 0.5, -0.4) }),
    thinking: face(S(0.95, 0.9, 0.45, 0.2, -6, 0.1, 0), null, { gx: 0.7, gy: -0.6, saccades: false, mouth: M(0.45, -0.1, 0, 0, 0.5) }),
    wink: face(S(1.05, 0.95, 0.5, 0, 0, 0.45, -0.05), S(1.05, 0.9, 0.5, 0.55, 0, 0.45, 0), { blink: false, mouth: M(0.8, 0.7, 0, 0, 0, true) }),
    scared: face(S(0.8, 1.1, 0.5, 0.1, -10, 0, 0), null, { motion: "shiver", mouth: M(0.9, -0.3, 0, 0.8) }),
    bored: face(S(1.05, 0.8, 0.4, 0.5, 0, 0.12, 0.05), null, { glint: false, mouth: M(0.7, -0.05) }),
    laugh: face(S(1, 0.9, 0.5, 0, 0, 0, -0.05), null, { glyph: "chevron", motion: "bounce", saccades: false, blink: false, mouth: M(1.05, 1, 0.9) }),
    starstruck: face(S(1.1, 1, 0.5, 0, 0, 0, -0.04), null, { glyph: "star", accent: true, motion: "bounce", blink: false, mouth: M(0.9, 0.8, 0.6) }),
    heart_eyes: face(S(1.1, 1, 0.5, 0, 0, 0, -0.04), null, { glyph: "heart", accent: true, motion: "float", blink: false, blush: true, mouth: M(0.8, 0.7, 0, 0, 0, true) }),
    knocked_out: face(S(0.9, 0.9, 0.5, 0, 0, 0, 0), null, { glyph: "cross", saccades: false, blink: false, motion: "float", mouth: M(0.9, -0.2, 0, 0.7) }),
    vortex: face(N, null, { glyph: "spiral", saccades: false, blink: false, mouth: M(1, 0, 0, 1) }),
    smug: face(S(1.05, 0.85, 0.45, 0.45, 0, 0.12, 0.02), S(1.05, 0.85, 0.45, 0.4, -6, 0.12, 0.02), { gx: -0.6, mouth: M(0.6, 0.4, 0, 0, 0.7) }),
    shy: face(S(0.95, 0.9, 0.5, 0.1, -4, 0.35, 0.05), null, { gx: -0.5, gy: 0.6, blush: true, mouth: M(0.4, 0.4) }),
    cry: face(S(0.95, 0.85, 0.45, 0.35, -20, 0.1, 0.1), null, { gy: 0.3, tears: true, mouth: M(0.8, -0.7, 0, 0.6) }),
    annoyed: face(S(1.05, 0.75, 0.4, 0.48, 0, 0.18, 0.03), null, { saccades: false, glint: false, mouth: M(0.7, -0.1) }),
    mischief: face(S(1, 0.85, 0.4, 0.3, 14, 0.3, 0), null, { gx: 0.5, mouth: M(0.9, 0.8, 0, 0, 0.35) }),
    yawn: face(S(1, 0.85, 0.45, 0.6, -4, 0.25, 0.06), null, { blink: false, saccades: false, glint: false, mouth: M(0.6, -0.05, 1) }),
  };
  const lerpShape = (a, b, t) => { const o = {}; for (const k in b) o[k] = a[k] + (b[k] - a[k]) * t; return o; };
  const lerpMouth = (a, b, t) => ({ w: a.w + (b.w - a.w) * t, curve: a.curve + (b.curve - a.curve) * t,
    open: a.open + (b.open - a.open) * t, wave: a.wave + (b.wave - a.wave) * t, tilt: a.tilt + (b.tilt - a.tilt) * t,
    cat: t < 0.5 ? a.cat : b.cat });

  // The animated state of one face (gaze, blinks, the shown expression).
  function createEyes(t) {
    return {
      base: "neutral", shown: "neutral", reactUntil: 0,
      l: Object.assign({}, N), r: Object.assign({}, N), m: M(0.75, 0.15),
      gx: 0, gy: 0, tx: 0, ty: 0, holdUntil: 0, nextSaccade: 0,
      blinking: false, blinkStart: 0, nextBlink: t + 2500, dbl: false, time: 0,
      talk: 0,
    };
  }
  function react(e, expr, ms, t) { e.shown = expr; e.reactUntil = t + ms; }
  function lookAt(e, x, y, ms, t) { e.tx = clamp(x, -1, 1); e.ty = clamp(y, -1, 1); e.holdUntil = t + ms; }

  // ------------------------------------------------------------------ accessories (core/ribbon.cc, core/accessories.cc)
  const f32 = Math.fround;
  const PAINT = { AccentLit: 0, AccentMid: 1, AccentShadow: 2, EyeLit: 3, EyeMid: 4, Light: 5 };
  const HEAD = [0, 1, 3, 4, 5];   // bow, hat, antenna, cat_ears, crown (bits)
  const ON_FACE = [2, 6, 7];      // glasses, cheeks, freckles

  function makeRibbon(w, h, tiltDeg) {
    const a = (tiltDeg * Math.PI) / 180, s = Math.min(w / 2, h / 1.4) * 0.72;
    const cx = w / 2, cy = h * 0.44, c = Math.cos(a), sn = Math.sin(a);
    const f = (u, v) => { const x = u * s, y = v * s; return [cx + x * c - y * sn, cy + x * sn + y * c]; };
    const parts = [];
    const tri = (p0, p1, p2, shade) => parts.push({ circle: false, p: [p0, p1, p2], shade });
    const circ = (p0, r, shade) => parts.push({ circle: true, p: [p0], r, shade });
    for (const sx of [-1, 1]) {
      const topIn = f(0, 0.06), topOut = f(0.3 * sx, 0), endOut = f(0.6 * sx, 0.84), notch = f(0.4 * sx, 0.66), endIn = f(0.18 * sx, 0.82);
      tri(topIn, topOut, endOut, "mid");
      tri(topIn, endOut, notch, "mid");
      tri(topIn, notch, endIn, sx < 0 ? "mid" : "shadow");
    }
    for (const sx of [-1, 1]) tri(f(0, 0), f(0.94 * sx, -0.5), f(0.94 * sx, 0.42), sx < 0 ? "lit" : "mid");
    circ(f(-0.6, -0.04), 0.4 * s, "lit");
    circ(f(0.6, -0.04), 0.4 * s, "mid");
    for (const sx of [-1, 1]) tri(f(0, 0), f(0.46 * sx, -0.18), f(0.46 * sx, 0.2), "shadow");
    circ(f(0, 0), 0.22 * s, "lit");
    return parts;
  }

  function frame(ox, oy, k, deg) {
    const c = Math.cos((deg * Math.PI) / 180), s = Math.sin((deg * Math.PI) / 180);
    const fn = (u, v) => [ox + (u * c - v * s) * k, oy + (u * s + v * c) * k];
    fn.k = k;
    return fn;
  }

  function build(bit, fa, k, shift) {
    const out = [];
    const tri = (a, b, c, paint) => out.push({ kind: "tri", paint, opa: 255, p: [a, b, c] });
    const circ = (c, r, paint, opa) => out.push({ kind: "circle", paint, opa: opa || 255, p: [c], r });
    const rect = (x1, y1, x2, y2, r, paint, opa) => out.push({ kind: "rect", paint, opa: opa || 255, p: [[x1, y1], [x2, y2]], r });
    const ring = (x1, y1, x2, y2, r, w, paint) => out.push({ kind: "ring", paint, opa: 255, p: [[x1, y1], [x2, y2]], r, w });
    const line = (a, b, w, paint) => out.push({ kind: "line", paint, opa: 255, p: [a, b], w });
    const P = PAINT, sz = fa.size * k;
    const top = fa.cy - fa.eye_h / 2 + shift;
    const lx = fa.cx - fa.spacing, rx = fa.cx + fa.spacing;
    const inw = Math.min(shift, fa.spacing), slx = lx + inw, srx = rx - inw;
    if (bit === 1) {  // party hat
      const f = frame(fa.cx - fa.spacing * 0.35, top + 10 * sz, sz, -14);
      tri(f(-46, 0), f(0, -104), f(0, 0), P.AccentLit);
      tri(f(0, -104), f(46, 0), f(0, 0), P.AccentMid);
      circ(f(-14, -26), 7 * sz, P.EyeLit);
      circ(f(14, -44), 6 * sz, P.EyeLit);
      circ(f(-4, -66), 5 * sz, P.EyeLit);
      line(f(-46, 0), f(46, 0), 9 * sz, P.AccentShadow);
      circ(f(0, -106), 13 * sz, P.Light);
    } else if (bit === 5) {  // crown
      const f = frame(fa.cx, top + 8 * sz, sz, 0);
      rect(f(-52, -24)[0], f(-52, -24)[1], f(52, 0)[0], f(52, 0)[1], 4 * sz, P.AccentMid);
      tri(f(-52, -20), f(-44, -70), f(-18, -20), P.AccentLit);
      tri(f(-22, -20), f(0, -82), f(22, -20), P.AccentLit);
      tri(f(18, -20), f(44, -70), f(52, -20), P.AccentMid);
      for (const x of [-44, 0, 44]) circ(f(x, x === 0 ? -86 : -74), 7 * sz, P.Light);
      for (const x of [-28, 0, 28]) circ(f(x, -12), 6 * sz, P.EyeLit);
    } else if (bit === 4) {  // cat ears
      for (const side of [-1, 1]) {
        const f = frame(side < 0 ? slx - fa.eye_w * 0.08 : srx + fa.eye_w * 0.08, top + 6 * sz, sz, side * 10);
        tri(f(-34 * side, 4), f(18 * side, -78), f(40 * side, 4), side < 0 ? P.EyeLit : P.EyeMid);
        tri(f(-16 * side, 0), f(16 * side, -54), f(26 * side, 0), P.AccentLit);
      }
    } else if (bit === 3) {  // antenna
      const f = frame(fa.cx, top + 4 * sz, sz, 0);
      line(f(0, 0), f(8, -40), 7 * sz, P.EyeMid);
      line(f(8, -40), f(0, -72), 7 * sz, P.EyeMid);
      circ(f(0, -86), 16 * sz, P.AccentLit);
      circ(f(-5, -91), 5 * sz, P.Light);
      rect(f(-14, -6)[0], f(-14, -6)[1], f(14, 6)[0], f(14, 6)[1], 6 * sz, P.EyeMid);
    } else if (bit === 0) {  // bow
      const f = frame(srx - 4 * sz, top + 22 * sz, sz, 0), w = 176, h = 118;
      const at = (q) => f(q[0] - w / 2, q[1] - h);
      const paint = { lit: P.AccentLit, mid: P.AccentMid, shadow: P.AccentShadow };
      for (const q of makeRibbon(w, h, 16)) {
        if (q.circle) circ(at(q.p[0]), q.r * sz, paint[q.shade]);
        else tri(at(q.p[0]), at(q.p[1]), at(q.p[2]), paint[q.shade]);
      }
    } else if (bit === 2) {  // glasses
      const pad = 12 * sz, hw = fa.eye_w / 2 + pad, hh = fa.eye_h / 2 + pad, stroke = 9 * sz;
      const rad = Math.min(hw, hh) * 0.55;
      for (const x of [lx, rx]) ring(x - hw, fa.cy - hh, x + hw, fa.cy + hh, rad, stroke, P.AccentLit);
      const gy = fa.cy - fa.eye_h * 0.12;
      line([lx + hw - stroke / 2, gy], [rx - hw + stroke / 2, gy], stroke, P.AccentLit);
      line([lx - hw + stroke / 2, gy - 8 * sz], [lx - hw - 26 * sz, gy - 16 * sz], stroke, P.AccentMid);
      line([rx + hw - stroke / 2, gy - 8 * sz], [rx + hw + 26 * sz, gy - 16 * sz], stroke, P.AccentMid);
    } else if (bit === 6) {  // cheeks
      for (const side of [-1, 1]) {
        const x = fa.cx + side * (fa.spacing + fa.eye_w * 0.18), y = fa.cy + fa.eye_h / 2 + 18 * sz;
        rect(x - 30 * sz, y - 11 * sz, x + 30 * sz, y + 11 * sz, 11 * sz, P.AccentLit, 190);
      }
    } else if (bit === 7) {  // freckles
      for (const side of [-1, 1]) {
        const x = fa.cx + side * (fa.spacing + fa.eye_w * 0.12), y = fa.cy + fa.eye_h / 2 + 16 * sz;
        for (const [dx, dy] of [[-14, 0], [0, 7], [14, -1]]) circ([x + dx * sz, y + dy * sz], 4 * sz, P.EyeMid, 220);
      }
    }
    return out;
  }

  function fits(parts, fa) {
    const lim = fa.screen_r - 4;
    const inside = (x, y, pad) => {
      const dx = Math.abs(x - fa.screen_cx) + fa.move_x, dy = Math.abs(y - fa.screen_cy) + fa.move_y;
      return Math.sqrt(dx * dx + dy * dy) + pad <= lim;
    };
    for (const p of parts) {
      if (p.kind === "tri") { if (!p.p.every((q) => inside(q[0], q[1], 0))) return false; }
      else if (p.kind === "circle") { if (!inside(p.p[0][0], p.p[0][1], p.r)) return false; }
      else if (p.kind === "rect" || p.kind === "ring") {
        for (const x of [p.p[0][0], p.p[1][0]]) for (const y of [p.p[0][1], p.p[1][1]]) if (!inside(x, y, (p.w || 0) / 2)) return false;
      } else if (!inside(p.p[0][0], p.p[0][1], p.w / 2) || !inside(p.p[1][0], p.p[1][1], p.w / 2)) return false;
    }
    return true;
  }

  // MakeAccessory: head accessories shrink, then slide, until they stay on the screen.
  function makeAccessory(bit, fa) {
    if (ON_FACE.includes(bit)) return build(bit, fa, 1, 0);
    for (const kMin of [0.8, 0.45]) {
      for (let shift = 0; shift <= (kMin > 0.5 ? 40 : 200); shift += 8) {
        for (let k = 1; k >= f32(kMin); k = f32(k * f32(0.95))) {
          const parts = build(bit, fa, k, shift);
          if (fits(parts, fa)) return parts;
        }
      }
    }
    return [];
  }

  function anchors(th, mouthShown) {
    return {
      cx: C, cy: C - (mouthShown ? 24 * th.size : 0), spacing: T.spacingPx(th, W),
      eye_w: EYE_W * th.size * th.eye_w, eye_h: EYE_H * th.size * th.eye_h, size: th.size,
      screen_cx: C, screen_cy: C, screen_r: C, move_x: 24, move_y: 16,
    };
  }

  // All the theme's accessories for the resting face: head ones, then face ones, each in
  // bit order (later parts draw on top), as the renderer's two layers.
  const accCache = new Map();
  function accessoryParts(th, mouthShown) {
    const key = T.format(th) + (mouthShown ? "|m" : "");
    if (accCache.has(key)) return accCache.get(key);
    const fa = anchors(th, mouthShown), parts = [];
    for (const group of [HEAD, ON_FACE]) {
      for (let bit = 0; bit < 8; bit++) if (group.includes(bit) && th.acc & (1 << bit)) parts.push(...makeAccessory(bit, fa));
    }
    if (accCache.size > 64) accCache.clear();
    accCache.set(key, parts);
    return parts;
  }

  function drawParts(ctx, parts, th, dx, dy) {
    const color = [th.accent, darken(th.accent, 45), darken(th.accent, 100), th.eye, darken(th.eye, 60), 0xf4f4f8];
    for (const p of parts) {
      ctx.globalAlpha = p.opa / 255;
      const c = css(color[p.paint]);
      if (p.kind === "tri") {
        ctx.beginPath();
        p.p.forEach(([x, y], i) => (i ? ctx.lineTo(x + dx, y + dy) : ctx.moveTo(x + dx, y + dy)));
        ctx.closePath(); ctx.fillStyle = c; ctx.fill();
      } else if (p.kind === "circle") {
        circle(ctx, p.p[0][0] + dx, p.p[0][1] + dy, p.r); ctx.fillStyle = c; ctx.fill();
      } else if (p.kind === "rect") {
        const [[x1, y1], [x2, y2]] = p.p;
        rr(ctx, x1 + dx, y1 + dy, x2 - x1, y2 - y1, p.r); ctx.fillStyle = c; ctx.fill();
      } else if (p.kind === "ring") {  // LVGL draws the border inside the box
        const [[x1, y1], [x2, y2]] = p.p, h = p.w / 2;
        rr(ctx, x1 + dx + h, y1 + dy + h, x2 - x1 - p.w, y2 - y1 - p.w, Math.max(0, p.r - h));
        ctx.lineWidth = p.w; ctx.strokeStyle = c; ctx.stroke();
      } else {
        ctx.beginPath(); ctx.moveTo(p.p[0][0] + dx, p.p[0][1] + dy); ctx.lineTo(p.p[1][0] + dx, p.p[1][1] + dy);
        ctx.lineWidth = p.w; ctx.lineCap = "round"; ctx.strokeStyle = c; ctx.stroke();
      }
    }
    ctx.globalAlpha = 1;
  }

  // ------------------------------------------------------------------ face rendering (eye_renderer.cc)
  function drawEye(ctx, s, mirror, cx, cy, extraH, glint, col, th) {
    const EW = EYE_W * th.size * th.eye_w, EH = EYE_H * th.size * th.eye_h;
    const w = Math.max(8, EW * s.w), h = Math.max(6, EH * s.h * extraH);
    const x0 = cx - w / 2, y0 = cy + s.dy * EH - h / 2;
    const rf = clamp(s.radius * th.roundness, 0, 0.5);
    ctx.save();
    rr(ctx, x0, y0, w, h, Math.min(w, h) * rf);
    ctx.clip();
    if (h > 24 && th.shading) {
      const sx = Math.max(3, w * 0.11), sy = Math.max(3, h * 0.1);
      ctx.fillStyle = css(darken(col, 120)); ctx.fillRect(x0, y0, w, h);
      const mw = w - sx / 2, mh = h - sy / 2, lw = w - sx, lh = h - sy;
      rr(ctx, x0, y0, mw, mh, Math.min(mw, mh) * rf); ctx.fillStyle = css(darken(col, 60)); ctx.fill();
      rr(ctx, x0, y0, lw, lh, Math.min(lw, lh) * rf); ctx.fillStyle = css(col); ctx.fill();
    } else {
      ctx.fillStyle = css(col); ctx.fillRect(x0, y0, w, h);
    }
    if (glint && h > 40) {
      const g = Math.max(6, w * 0.16);
      circle(ctx, x0 + w * 0.2 + g / 2, y0 + h * 0.14 + g / 2, g / 2);
      ctx.fillStyle = "rgba(255,255,255,0.86)"; ctx.fill();
    }
    ctx.fillStyle = css(th.bg);  // the lids are background-coloured blocks
    if (s.top > 0.01 || Math.abs(s.tilt) > 0.5) {
      const lw = w * 2, lh = h + 8;
      ctx.save();
      ctx.translate(x0 + w / 2, y0 + s.top * h);
      ctx.rotate(((mirror ? -s.tilt : s.tilt) * Math.PI) / 180);
      ctx.fillRect(-lw / 2, -lh, lw, lh);
      ctx.restore();
    }
    if (s.bottom > 0.01) {
      const bw = w * 1.5, bh = h * 1.2;
      ctx.beginPath();
      ctx.ellipse(x0 + w / 2, y0 + h * (1 - s.bottom) + bh / 2, bw / 2, bh / 2, 0, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();
  }

  function drawGlyph(ctx, kind, mirror, cx, cy, scale, col, sz, t) {
    const R = 56 * sz * scale, pulse = 1 + 0.07 * Math.sin(t * 8);
    let stroke = Math.max(6, 13 * sz);
    const p = [];
    if (kind === "spiral") {
      const rot = t * 9, rMax = R * (1 + 0.06 * Math.sin(t * 5));
      for (let i = 0; i < 64; i++) {
        const u = i / 63, a = u * 2.6 * 2 * Math.PI + rot, r = rMax * (0.06 + 0.94 * u);
        p.push([r * Math.cos(a), r * Math.sin(a)]);
      }
      stroke = Math.max(5, 10 * sz);
    } else if (kind === "chevron") {
      const s = mirror ? -1 : 1;
      p.push([-0.5 * R * s, -0.55 * R], [0.5 * R * s, 0], [-0.5 * R * s, 0.55 * R]);
      stroke = Math.max(7, 16 * sz);
    } else if (kind === "star") {
      const r0 = R * pulse, spin = Math.sin(t * 3) * 0.15;
      for (let i = 0; i <= 10; i++) {
        const a = -Math.PI / 2 + spin + (i * Math.PI) / 5, r = i % 2 ? r0 * 0.45 : r0;
        p.push([r * Math.cos(a), r * Math.sin(a)]);
      }
    } else if (kind === "heart") {
      const k = (R * pulse) / 17;
      for (let i = 0; i <= 40; i++) {
        const a = (2 * Math.PI * i) / 40;
        const x = 16 * Math.pow(Math.sin(a), 3);
        const y = -(13 * Math.cos(a) - 5 * Math.cos(2 * a) - 2 * Math.cos(3 * a) - Math.cos(4 * a));
        p.push([x * k, (y + 2) * k]);
      }
    } else if (kind === "cross") {
      const a = 0.5 * R;
      p.push([-a, -a], [a, a], [0, 0], [a, -a], [-a, a]);
      stroke = Math.max(7, 15 * sz);
    }
    ctx.beginPath();
    p.forEach(([x, y], i) => (i ? ctx.lineTo(cx + x, cy + y) : ctx.moveTo(cx + x, cy + y)));
    ctx.strokeStyle = css(col); ctx.lineWidth = stroke; ctx.lineJoin = "round"; ctx.lineCap = "round";
    ctx.stroke();
  }

  function drawMouth(ctx, m, cx, cy, col, th, t) {
    const sz = th.size, a = 42 * sz * th.mouth_width * m.w;
    if (m.open > 0.08) {
      const oh = Math.max(6, 60 * sz * m.open);
      ctx.fillStyle = css(darken(col, 60));
      if (m.curve > 0.05) {  // "D" grin: the lower half of an ellipse
        ctx.save();
        ctx.beginPath(); ctx.rect(cx - a, cy - oh / 3, 2 * a, oh); ctx.clip();
        ctx.beginPath(); ctx.ellipse(cx, cy - oh / 3, a, oh, 0, 0, Math.PI * 2); ctx.fill();
        ctx.restore();
      } else {               // "O"
        const bw = Math.max((oh * 3) / 4, 1.4 * a);
        ctx.beginPath(); ctx.ellipse(cx, cy, bw / 2, oh / 2, 0, 0, Math.PI * 2); ctx.fill();
      }
      return;
    }
    const k = 26 * sz;
    ctx.beginPath();
    for (let i = 0; i < 25; i++) {
      const u = -1 + (2 * i) / 24;
      let y = m.curve * k * (1 - u * u);
      if (m.cat) { const v = 2 * Math.abs(u) - 1; y = 0.45 * k * (1 - v * v) * (m.curve >= 0 ? 1 : -1); }
      y += m.wave * 7 * sz * Math.sin(u * 3 * Math.PI + t * 8);
      y -= m.tilt * 12 * sz * u;
      i ? ctx.lineTo(cx + a * u, cy + y) : ctx.moveTo(cx + a * u, cy + y);
    }
    ctx.strokeStyle = css(col); ctx.lineWidth = Math.max(3, Math.floor(th.mouth_thickness * sz));
    ctx.lineCap = "round"; ctx.lineJoin = "round";
    ctx.stroke();
  }

  // Advances the face by dt seconds (at time t, ms) and draws it over the whole screen.
  // opts: mouth (the mouth setting, default on), reduced (no motion), rand (0..1 source).
  function draw(ctx, th, e, dt, t, opts) {
    opts = opts || {};
    const rand = opts.rand || Math.random;
    e.time += dt;
    if (e.reactUntil && t >= e.reactUntil) { e.reactUntil = 0; e.shown = e.base; }
    const f = FACES[e.shown] || FACES.neutral;
    const k = approach(dt, 14);
    e.l = lerpShape(e.l, f.left, k);
    e.r = lerpShape(e.r, f.right, k);
    e.m = lerpMouth(e.m, f.mouth, k);

    if (t < e.holdUntil) { /* LookAt */ }
    else if (f.gx || f.gy) { e.tx = f.gx; e.ty = f.gy; }
    else if (!f.saccades) { e.tx = e.ty = 0; }
    else if (t >= e.nextSaccade) {
      const centre = rand() < 0.3;
      e.tx = centre ? 0 : (rand() - 0.5) * 1.5;
      e.ty = centre ? 0 : (rand() - 0.5) * 1.0;
      e.nextSaccade = t + 900 + rand() * 2600;
    }
    const gk = approach(dt, 20);
    e.gx += (e.tx - e.gx) * gk;
    e.gy += (e.ty - e.gy) * gk;

    let closed = 0;
    if (f.blink) {
      if (!e.blinking && t >= e.nextBlink) { e.blinking = true; e.blinkStart = t; }
      if (e.blinking) {
        const el = t - e.blinkStart;
        if (el < 0) closed = 0;
        else if (el < 150) closed = Math.sin((Math.PI * el) / 150);
        else if (!e.dbl && rand() < 0.18) { e.dbl = true; e.blinkStart = t + 60; }
        else { e.blinking = false; e.dbl = false; e.nextBlink = t + 2000 + rand() * 4000; }
      }
    } else e.blinking = false;
    const extraH = (1 - 0.92 * closed) * (1 + 0.02 * Math.sin(e.time * 2.2));

    let ldx = 0, ldy = 0, rdx = 0, rdy = 0;
    const tt = e.time;
    if (!opts.reduced) {
      if (f.motion === "bounce") ldy = rdy = -Math.abs(Math.sin(tt * 7)) * 10;
      else if (f.motion === "shiver") { ldx = rdx = (rand() - 0.5) * 6; ldy = rdy = (rand() - 0.5) * 6; }
      else if (f.motion === "spin") { ldx = Math.cos(tt * 6) * 16; ldy = Math.sin(tt * 6) * 16; rdx = -ldx; rdy = -ldy; }
      else if (f.motion === "float") ldy = rdy = Math.sin(tt * 1.6) * 6;
    }
    // Speaking: the eyes lift and stretch a little with the voice.
    const lift = e.talk * 8, stretch = e.talk * 0.06, rock = e.talk > 0 ? Math.sin(tt * 3) * 3 : 0;
    const mdx = (ldx + rdx) / 2, mdy = (ldy + rdy) / 2;
    ldy += rock - lift; rdy += -rock - lift;

    const sz = th.size, col = f.accent ? th.accent : th.eye;
    const mouthShown = opts.mouth !== false && th.mouth !== "none";
    const faceLift = mouthShown ? 24 * sz : 0;
    const cx = C + e.gx * 58, cy = C - faceLift + e.gy * 42;
    const spacing = T.spacingPx(th, W);
    const EW = EYE_W * sz * th.eye_w, EH = EYE_H * sz * th.eye_h;
    const L = Object.assign({}, e.l), R = Object.assign({}, e.r);
    L.w *= 1 - 0.07 * e.gx; R.w *= 1 + 0.07 * e.gx;
    for (const s of [L, R]) { s.h *= 1 + stretch; s.w *= 1 - 0.5 * stretch; }

    ctx.fillStyle = css(th.bg); ctx.fillRect(0, 0, W, W);
    for (let side = 0; side < 2; side++) {
      const s = side ? R : L;
      const ex = cx + (side ? spacing + rdx : -spacing + ldx), ey = cy + (side ? rdy : ldy);
      if (f.glyph) drawGlyph(ctx, f.glyph, side === 1, ex, ey, s.w, col, sz, tt);
      else drawEye(ctx, s, side === 1, ex, ey, extraH, f.glint && th.glint, col, th);
      const w = EW * s.w, h = EH * s.h, ey2 = ey + s.dy * EH;
      const outer = side ? 1 : -1;
      if (f.blush) {
        ctx.beginPath();
        ctx.ellipse(ex + outer * w * 0.25, ey2 + h / 2 + 4 * sz + 11 * sz, 29 * sz, 11 * sz, 0, 0, Math.PI * 2);
        ctx.fillStyle = "rgba(255,111,145,0.82)"; ctx.fill();
      }
      if (f.tears) {
        const ph = (tt * 0.9 + (side ? 0.5 : 0)) % 1;
        ctx.beginPath();
        ctx.ellipse(ex + outer * w * 0.32, ey2 + h / 2 - 18 * sz + ph * ph * 110 * sz, 8 * sz, 11 * sz, 0, 0, Math.PI * 2);
        ctx.fillStyle = `rgba(127,216,255,${0.9 * (1 - ph)})`; ctx.fill();
      }
    }
    if (mouthShown) {
      const m = Object.assign({}, e.m);
      if (e.talk > 0) { m.open = Math.max(m.open, 0.9 * e.talk); m.wave = 0; m.cat = false; }
      else if (th.mouth === "cat" && m.open <= 0.08) m.cat = true;
      drawMouth(ctx, m, C + e.gx * 58 * 0.6 + mdx, C + 100 * sz + e.gy * 42 * 0.5 + mdy, col, th, tt);
    }
    // Accessories ride on the face: the gaze, and the eyes' bounce (their mean).
    if (th.acc) drawParts(ctx, accessoryParts(th, mouthShown), th, Math.trunc(e.gx * 58), Math.trunc(e.gy * 42) + Math.trunc((ldy + rdy) / 2));
    if (e.shown === "asleep") {
      const ph = (tt * 0.5) % 1;
      ctx.globalAlpha = 1 - ph;
      ctx.font = `700 34px ${FONT}`; ctx.fillStyle = css(th.eye); ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.fillText("z", C + 70 + ph * 20, C - 120 - ph * 40);
      ctx.font = `700 24px ${FONT}`;
      ctx.fillText("z", C + 98 + ph * 20, C - 150 - ph * 40);
      ctx.globalAlpha = 1;
    }
  }

  // ------------------------------------------------------------------ gallery icon (pet_ui.cc DrawThemeIcon)
  function drawIcon(ctx, t, cx, cy, d, worn) {
    const k = (v) => (v * d) / 100;
    const deco = (x, y, w, h, color, r) => { rr(ctx, cx + x - w / 2, cy + y - h / 2, w, h, r); ctx.fillStyle = css(color); ctx.fill(); };
    circle(ctx, cx, cy, d / 2); ctx.fillStyle = css(t.bg !== 0 ? t.bg : 0x1c1c1e); ctx.fill();
    ctx.lineWidth = worn ? 5 : 2; ctx.strokeStyle = worn ? "#fff" : css(t.eye, 0.4);
    circle(ctx, cx, cy, d / 2 - ctx.lineWidth / 2); ctx.stroke();
    const ew = k(22 * t.size * t.eye_w), eh = k(32 * t.size * t.eye_h), r = Math.min(ew / 2, k(9 * t.roundness));
    const ex = k((T.spacingPx(t, W) * 18) / 98), mouth = t.mouth !== "none", ey = mouth ? -k(9) : -k(6);
    for (const side of [-1, 1]) {
      deco(side * ex, ey, ew, eh, t.eye, r);
      if (t.glint) { const g = Math.max(2, ew / 4); deco(side * ex - ew / 5, ey - eh / 4, g, g, 0xffffff, g); }
      ctx.globalAlpha = 0.5; deco(side * k(27), k(14), k(14), k(7), t.accent, k(7)); ctx.globalAlpha = 1;
    }
    if (t.mouth === "line") deco(0, k(22), k(16 * t.mouth_width), Math.max(2, k(t.mouth_thickness * 0.35)), t.eye, k(4));
    else if (t.mouth === "cat") {
      ctx.font = `700 ${k(14)}px ${FONT}`; ctx.fillStyle = css(t.eye); ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.fillText("w", cx, cy + k(19));
    }
    if (t.acc & 1) {
      deco(k(14), -k(34), k(14), k(12), t.accent, k(6));
      deco(k(28), -k(34), k(14), k(12), t.accent, k(6));
      deco(k(21), -k(34), k(7), k(7), t.accent, k(4));
    }
  }

  window.DeskFace = { W, C, FACES, createEyes, react, lookAt, draw, drawIcon, makeAccessory, anchors, css, darken };
})();
