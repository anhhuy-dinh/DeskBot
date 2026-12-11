// DeskBot simulator: the round screen of the real bot, drawn on a canvas. The faces, the
// galleries and the apps follow the firmware (firmware/main/pet: expressions.cc,
// eye_renderer.cc, pet_ui.cc, touch_gesture.cc, mood.cc), so what you try here is what
// the bot does. Own code, no dependencies, nothing leaves the page.
(function () {
  "use strict";
  const canvas = document.getElementById("sim-screen");
  if (!canvas || !canvas.getContext) return;
  const ctx = canvas.getContext("2d");
  const W = 466, C = 233;
  const FONT = '"Manrope", "Avenir Next", "Segoe UI", sans-serif';
  const live = document.getElementById("sim-live");
  const transcript = document.getElementById("sim-transcript");
  const soundBtn = document.getElementById("sim-sound");
  const reduced = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  // ------------------------------------------------------------------ helpers
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const now = () => performance.now();
  const rand = () => Math.random();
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
  function rr(x, y, w, h, r) {
    r = Math.max(0, Math.min(r, w / 2, h / 2));
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.arcTo(x + w, y, x + w, y + h, r);
    ctx.arcTo(x + w, y + h, x, y + h, r);
    ctx.arcTo(x, y + h, x, y, r);
    ctx.arcTo(x, y, x + w, y, r);
    ctx.closePath();
  }
  function circle(x, y, r) { ctx.beginPath(); ctx.arc(x, y, r, 0, Math.PI * 2); }
  function text(s, x, y, size, color, weight, align) {
    ctx.font = `${weight || 600} ${size}px ${FONT}`;
    ctx.fillStyle = color;
    ctx.textAlign = align || "center";
    ctx.textBaseline = "middle";
    ctx.fillText(s, x, y);
  }
  function say(msg) { if (live) live.textContent = msg; }

  // ------------------------------------------------------------------ themes (core/themes.cc)
  const THEMES = [
    { name: "aqua", eye: 0x35e6ff, accent: 0xff5fa2, size: 1.0, round: 1.0 },
    { name: "sunny", eye: 0xffc93c, accent: 0xff6b6b, size: 1.0, round: 1.0 },
    { name: "mint", eye: 0x5cffb0, accent: 0xff7ac8, size: 0.95, round: 1.0 },
    { name: "ember", eye: 0xff6b3d, accent: 0xffd23f, size: 1.05, round: 0.6 },
    { name: "snow", eye: 0xf2f4ff, accent: 0xff8fb8, size: 1.0, round: 1.0 },
    { name: "robo", eye: 0x7cff4f, accent: 0xff4f7c, size: 1.1, round: 0.3 },
    { name: "pink", eye: 0xff9acd, accent: 0xff3d8b, size: 1.0, round: 1.0, ribbon: true },
  ];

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

  // ------------------------------------------------------------------ state
  const st = {
    screen: "eyes",
    theme: 3,  // ember, like the photos
    brightness: 80, volume: 60, sound: true, mouth: true,
    sleepMin: 3, napMin: 5, tz: -new Date().getTimezoneOffset(), clockShift: 0,
    alarmOn: false, alarmH: 7, alarmM: 0,
    clockFrom: "eyes",
  };
  const eyes = {
    base: "neutral", shown: "neutral", reactUntil: 0,
    l: Object.assign({}, N), r: Object.assign({}, N), m: M(0.75, 0.15),
    gx: 0, gy: 0, tx: 0, ty: 0, holdUntil: 0, nextSaccade: 0,
    blinking: false, blinkStart: 0, nextBlink: now() + 2500, dbl: false, time: 0,
    talk: 0,
  };
  let lastTouch = now(), happiness = 0.3, tapWindow = 0, taps = 0, variant = 0;

  function react(expr, ms) { eyes.shown = expr; eyes.reactUntil = now() + ms; }
  function lookAt(x, y, ms) { eyes.tx = x; eyes.ty = y; eyes.holdUntil = now() + ms; }

  // ------------------------------------------------------------------ sound (core/sfx.cc, simplified)
  let audio = null, master = null;
  function ensureAudio() {
    if (audio || !window.AudioContext) return audio;
    audio = new AudioContext();
    master = audio.createGain();
    master.connect(audio.destination);
    return audio;
  }
  function tone(type, f0, f1, dur, at, vol) {
    const a = ensureAudio();
    if (!a || !st.sound) return;
    master.gain.value = (st.volume / 100) * 0.35;
    const t = a.currentTime + (at || 0);
    const o = a.createOscillator(), g = a.createGain();
    o.type = type;
    o.frequency.setValueAtTime(f0, t);
    o.frequency.exponentialRampToValueAtTime(Math.max(20, f1), t + dur);
    g.gain.setValueAtTime(0.0001, t);
    g.gain.exponentialRampToValueAtTime(vol || 0.6, t + 0.01);
    g.gain.exponentialRampToValueAtTime(0.0001, t + dur);
    o.connect(g); g.connect(master);
    o.start(t); o.stop(t + dur + 0.02);
  }
  const SFX = {
    pop: () => tone("sine", 700, 220, 0.09),
    boing: () => { tone("sine", 180, 520, 0.18); tone("sine", 520, 260, 0.2, 0.17); },
    giggle: () => { for (let i = 0; i < 5; i++) tone("triangle", 900 + i * 90, 1250 + i * 60, 0.07, i * 0.085, 0.4); },
    chirp: () => tone("sine", 1300, 2300, 0.11),
    sparkle: () => { for (let i = 0; i < 6; i++) tone("sine", 1900 + rand() * 1500, 2600 + rand() * 900, 0.08, i * 0.05, 0.25); },
    happy: () => { tone("triangle", 660, 660, 0.12); tone("triangle", 880, 880, 0.16, 0.12); },
    raspberry: () => tone("sawtooth", 110, 70, 0.4, 0, 0.3),
    sad: () => { tone("triangle", 520, 480, 0.2); tone("triangle", 420, 330, 0.35, 0.2); },
    alarm: () => { for (let i = 0; i < 4; i++) tone("square", 1050, 1050, 0.09, i * 0.16, 0.25); },
  };
  const sfx = (name) => SFX[name] && SFX[name]();

  // ------------------------------------------------------------------ face rendering (eye_renderer.cc)
  function theme() { return THEMES[st.theme]; }

  function drawEye(s, mirror, cx, cy, extraH, glint, col, sz, roundness) {
    const w = Math.max(8, 118 * sz * s.w), h = Math.max(6, 150 * sz * s.h * extraH);
    const x0 = cx - w / 2, y0 = cy + s.dy * 150 * sz - h / 2;
    const rf = clamp(s.radius * roundness, 0, 0.5);
    ctx.save();
    rr(x0, y0, w, h, Math.min(w, h) * rf);
    ctx.clip();
    if (h > 24) {
      const sx = Math.max(3, w * 0.11), sy = Math.max(3, h * 0.1);
      ctx.fillStyle = css(darken(col, 120)); ctx.fillRect(x0, y0, w, h);
      const mw = w - sx / 2, mh = h - sy / 2, lw = w - sx, lh = h - sy;
      rr(x0, y0, mw, mh, Math.min(mw, mh) * rf); ctx.fillStyle = css(darken(col, 60)); ctx.fill();
      rr(x0, y0, lw, lh, Math.min(lw, lh) * rf); ctx.fillStyle = css(col); ctx.fill();
    } else {
      ctx.fillStyle = css(col); ctx.fillRect(x0, y0, w, h);
    }
    if (glint && h > 40) {
      const g = Math.max(6, w * 0.16);
      circle(x0 + w * 0.2 + g / 2, y0 + h * 0.14 + g / 2, g / 2);
      ctx.fillStyle = "rgba(255,255,255,0.9)"; ctx.fill();
    }
    ctx.fillStyle = "#000";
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
    return { w: 118 * sz * s.w, h: 150 * sz * s.h };
  }

  function drawGlyph(kind, mirror, cx, cy, scale, col, sz) {
    const R = 56 * sz * scale, t = eyes.time;
    const pulse = 1 + 0.07 * Math.sin(t * 8);
    let stroke = Math.max(6, 13 * sz);
    const p = [];
    if (kind === "spiral") {
      const rot = t * 9, rMax = R * (1 + 0.06 * Math.sin(t * 5));
      for (let i = 0; i < 64; i++) {
        const u = i / 63, th = u * 2.6 * 2 * Math.PI + rot, r = rMax * (0.06 + 0.94 * u);
        p.push([r * Math.cos(th), r * Math.sin(th)]);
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

  function drawMouth(m, cx, cy, col, sz) {
    const a = 42 * sz * m.w;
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
      y += m.wave * 7 * sz * Math.sin(u * 3 * Math.PI + eyes.time * 8);
      y -= m.tilt * 12 * sz * u;
      i ? ctx.lineTo(cx + a * u, cy + y) : ctx.moveTo(cx + a * u, cy + y);
    }
    ctx.strokeStyle = css(col); ctx.lineWidth = Math.max(5, 10 * sz); ctx.lineCap = "round"; ctx.lineJoin = "round";
    ctx.stroke();
  }

  function drawRibbon(cx, cy, col) {
    // A bow over the right eye, lit from the top left.
    ctx.save();
    ctx.translate(cx, cy);
    ctx.rotate((16 * Math.PI) / 180);
    const lit = css(col), mid = css(darken(col, 45)), dark = css(darken(col, 100));
    const tri = (pts, c) => { ctx.beginPath(); pts.forEach(([x, y], i) => (i ? ctx.lineTo(x, y) : ctx.moveTo(x, y))); ctx.closePath(); ctx.fillStyle = c; ctx.fill(); };
    tri([[-8, 0], [-80, -46], [-74, 44]], lit);
    tri([[-8, 0], [-74, 44], [-46, 14]], dark);
    tri([[8, 0], [80, -46], [74, 44]], mid);
    tri([[8, 0], [74, 44], [46, 14]], dark);
    circle(0, 0, 18); ctx.fillStyle = lit; ctx.fill();
    circle(5, 5, 9); ctx.fillStyle = mid; ctx.fill();
    ctx.restore();
  }

  function drawFace(dt) {
    const t0 = now();
    eyes.time += dt;
    if (eyes.reactUntil && t0 >= eyes.reactUntil) { eyes.reactUntil = 0; eyes.shown = eyes.base; }
    const f = FACES[eyes.shown] || FACES.neutral;
    const k = approach(dt, 14);
    eyes.l = lerpShape(eyes.l, f.left, k);
    eyes.r = lerpShape(eyes.r, f.right, k);
    eyes.m = lerpMouth(eyes.m, f.mouth, k);

    if (t0 < eyes.holdUntil) { /* LookAt */ }
    else if (f.gx || f.gy) { eyes.tx = f.gx; eyes.ty = f.gy; }
    else if (!f.saccades) { eyes.tx = eyes.ty = 0; }
    else if (t0 >= eyes.nextSaccade) {
      const centre = rand() < 0.3;
      eyes.tx = centre ? 0 : (rand() - 0.5) * 1.5;
      eyes.ty = centre ? 0 : (rand() - 0.5) * 1.0;
      eyes.nextSaccade = t0 + 900 + rand() * 2600;
    }
    const gk = approach(dt, 20);
    eyes.gx += (eyes.tx - eyes.gx) * gk;
    eyes.gy += (eyes.ty - eyes.gy) * gk;

    let closed = 0;
    if (f.blink) {
      if (!eyes.blinking && t0 >= eyes.nextBlink) { eyes.blinking = true; eyes.blinkStart = t0; }
      if (eyes.blinking) {
        const e = t0 - eyes.blinkStart;
        if (e < 0) closed = 0;
        else if (e < 150) closed = Math.sin((Math.PI * e) / 150);
        else if (!eyes.dbl && rand() < 0.18) { eyes.dbl = true; eyes.blinkStart = t0 + 60; }
        else { eyes.blinking = false; eyes.dbl = false; eyes.nextBlink = t0 + 2000 + rand() * 4000; }
      }
    } else eyes.blinking = false;
    const extraH = (1 - 0.92 * closed) * (1 + 0.02 * Math.sin(eyes.time * 2.2));

    let ldx = 0, ldy = 0, rdx = 0, rdy = 0;
    const tt = eyes.time;
    if (!reduced) {
      if (f.motion === "bounce") ldy = rdy = -Math.abs(Math.sin(tt * 7)) * 10;
      else if (f.motion === "shiver") { ldx = rdx = (rand() - 0.5) * 6; ldy = rdy = (rand() - 0.5) * 6; }
      else if (f.motion === "spin") { ldx = Math.cos(tt * 6) * 16; ldy = Math.sin(tt * 6) * 16; rdx = -ldx; rdy = -ldy; }
      else if (f.motion === "float") ldy = rdy = Math.sin(tt * 1.6) * 6;
    }
    // Speaking: the eyes lift and stretch a little with the voice.
    const lift = eyes.talk * 8, stretch = eyes.talk * 0.06, rock = eyes.talk > 0 ? Math.sin(tt * 3) * 3 : 0;
    const mdx = (ldx + rdx) / 2, mdy = (ldy + rdy) / 2;
    ldy += rock - lift; rdy += -rock - lift;

    const th = theme(), sz = th.size;
    const col = f.accent ? th.accent : th.eye;
    const faceLift = st.mouth ? 24 * sz : 0;
    const cx = C + eyes.gx * 58, cy = C - faceLift + eyes.gy * 42;
    const spacing = 98 * sz;
    const L = Object.assign({}, eyes.l), R = Object.assign({}, eyes.r);
    L.w *= 1 - 0.07 * eyes.gx; R.w *= 1 + 0.07 * eyes.gx;
    for (const e of [L, R]) { e.h *= 1 + stretch; e.w *= 1 - 0.5 * stretch; }

    for (let side = 0; side < 2; side++) {
      const s = side ? R : L;
      const ex = cx + (side ? spacing + rdx : -spacing + ldx), ey = cy + (side ? rdy : ldy);
      if (f.glyph) drawGlyph(f.glyph, side === 1, ex, ey, s.w, col, sz);
      else drawEye(s, side === 1, ex, ey, extraH, f.glint, col, sz, th.round);
      const w = 118 * sz * s.w, h = 150 * sz * s.h, ey2 = ey + s.dy * 150 * sz;
      const outer = side ? 1 : -1;
      if (f.blush) {
        ctx.beginPath();
        ctx.ellipse(ex + outer * w * 0.25, ey2 + h / 2 + 4 * sz + 11 * sz, 29 * sz, 11 * sz, 0, 0, Math.PI * 2);
        ctx.fillStyle = "rgba(255,111,145,0.6)"; ctx.fill();
      }
      if (f.tears) {
        const ph = (tt * 0.9 + (side ? 0.5 : 0)) % 1;
        ctx.beginPath();
        ctx.ellipse(ex + outer * w * 0.32, ey2 + h / 2 - 18 * sz + ph * ph * 110 * sz, 8 * sz, 11 * sz, 0, 0, Math.PI * 2);
        ctx.fillStyle = `rgba(127,216,255,${0.9 * (1 - ph)})`; ctx.fill();
      }
    }
    if (th.ribbon) drawRibbon(cx + spacing + 40 * sz, cy + rdy - 112 * sz, th.accent);
    if (st.mouth) {
      const m = Object.assign({}, eyes.m);
      if (eyes.talk > 0) { m.open = Math.max(m.open, 0.9 * eyes.talk); m.wave = 0; m.cat = false; }
      drawMouth(m, C + eyes.gx * 58 * 0.6 + mdx, C + 100 * sz + eyes.gy * 42 * 0.5 + mdy, col, sz);
    }
    if (eyes.shown === "asleep") {
      const ph = (tt * 0.5) % 1;
      ctx.globalAlpha = 1 - ph;
      text("z", C + 70 + ph * 20, C - 120 - ph * 40, 34, css(th.eye), 700);
      text("z", C + 98 + ph * 20, C - 150 - ph * 40, 24, css(th.eye), 700);
      ctx.globalAlpha = 1;
    }
  }

  // ------------------------------------------------------------------ mood, idle and naps (mood.cc, simplified)
  // Time runs faster here: one minute of the bot's sleep settings is 10 s.
  function idleBase(t) {
    const idle = (t - lastTouch) / 1000, sleep = st.sleepMin * 10;
    if (idle > sleep) return "asleep";
    if (idle > (sleep * 2) / 3) return "sleepy";
    if (idle > sleep / 3) return "bored";
    return happiness > 0.75 ? "happy" : "neutral";
  }
  let nextQuirk = now() + 9000;
  function updateMood(t) {
    const base = idleBase(t);
    if (base !== eyes.base) {
      if (base === "sleepy" && eyes.base === "bored") react("yawn", 1800);
      eyes.base = base;
      if (!eyes.reactUntil) eyes.shown = base;
    }
    happiness = Math.max(0.1, happiness - 0.00002);
    if (st.screen === "eyes" && !talk.state && base !== "asleep" && t > nextQuirk && !eyes.reactUntil) {
      const q = ["smug", "mischief", "thinking", "happy"][Math.floor(rand() * 4)];
      react(q, 1400);
      nextQuirk = t + 9000 + rand() * 9000;
    }
  }
  function touched() {
    const wasAsleep = eyes.base === "asleep";
    lastTouch = now();
    if (wasAsleep) { eyes.base = "neutral"; return true; }
    return false;
  }
  function stimulus(kind) {
    const wasAsleep = touched();
    variant++;
    if (kind === "tap") {
      if (wasAsleep) { react("surprised", 1200); sfx("boing"); return; }
      const t = now();
      if (t - tapWindow > 4000) { tapWindow = t; taps = 0; }
      if (++taps >= 6) { taps = 0; happiness -= 0.1; react("annoyed", 1800); sfx("raspberry"); return; }
      happiness = Math.min(1, happiness + 0.02);
      const opts = [["happy", 900, "pop"], ["laugh", 1300, "giggle"], ["happy", 900, "chirp"], ["wink", 1100, "pop"], ["surprised", 900, "boing"]];
      const [e, ms, snd] = opts[Math.floor(rand() * opts.length)];
      react(e, ms); sfx(snd);
    } else if (kind === "pet") {
      happiness = Math.min(1, happiness + 0.12);
      const opts = happiness > 0.8
        ? [["love", 2200, "happy"], ["heart_eyes", 2400, "sparkle"], ["shy", 2200, "giggle"]]
        : [["happy", 2200, "happy"], ["shy", 2000, "chirp"]];
      const [e, ms, snd] = opts[variant % opts.length];
      react(e, ms); sfx(snd);
    } else if (kind === "longpress") {
      happiness = Math.min(1, happiness + 0.08);
      react("heart_eyes", 2500); sfx("sparkle");
    }
  }

  // ------------------------------------------------------------------ talking to Muse (a demo)
  const REPLIES = [
    "Hi! I'm DeskBot. On a real one, Muse answers whatever you ask, out loud.",
    "I can run a timer, roll a dice, or just keep you company while you work.",
    "Swipe left for my apps, right for my colours, and up for the clock.",
    "Every face I make is drawn in code. No pictures at all!",
    "Pet me by stroking the screen. I like that.",
  ];
  let replyIndex = 0;
  const talk = { state: "", until: 0, text: "", utter: null };
  function startTalk() {
    if (talk.state) return;
    touched();
    talk.state = "listening"; talk.until = now() + 2600;
    lookAt(0, -0.3, 2600);
    sfx("chirp");
    say("Listening. Tap to send.");
    showTranscript("Listening… (this demo doesn't use your microphone)");
  }
  function sendTalk() {
    talk.state = "thinking"; talk.until = now() + 1100;
    react("thinking", 1100);
    sfx("pop");
    showTranscript("Thinking…");
  }
  function speak() {
    talk.state = "speaking";
    talk.text = REPLIES[replyIndex++ % REPLIES.length];
    showTranscript("Muse (demo): " + talk.text);
    say(talk.text);
    const synth = window.speechSynthesis;
    talk.until = now() + 600 + talk.text.length * 62;
    if (st.sound && synth && window.SpeechSynthesisUtterance) {
      try {
        synth.cancel();
        const u = new SpeechSynthesisUtterance(talk.text);
        const voices = synth.getVoices().filter((v) => /^en/i.test(v.lang));
        const local = voices.find((v) => v.localService) || voices[0];
        if (local) u.voice = local;
        u.rate = 1.05; u.pitch = 1.15; u.volume = st.volume / 100;
        u.onend = () => { if (talk.state === "speaking") talk.until = now() + 150; };
        talk.until = now() + 30000;  // ends with the voice
        talk.utter = u;
        synth.speak(u);
      } catch (e) { /* the mouth still moves */ }
    }
  }
  function stopTalk() {
    if (window.speechSynthesis) window.speechSynthesis.cancel();
    talk.state = ""; talk.utter = null;
    eyes.talk = 0;
  }
  function updateTalk(t, dt) {
    let level = 0;
    if (talk.state === "listening" && t > talk.until) sendTalk();
    else if (talk.state === "thinking" && t > talk.until) speak();
    else if (talk.state === "speaking") {
      if (t > talk.until) { stopTalk(); react("happy", 900); }
      else {
        // A syllable-like envelope: open and close a few times a second.
        const s = Math.abs(Math.sin(t / 95)) * (0.55 + 0.45 * Math.abs(Math.sin(t / 410)));
        level = s > 0.2 ? s : 0;
      }
    }
    eyes.talk += (level - eyes.talk) * approach(dt, 18);
    if (eyes.talk < 0.02 && level === 0) eyes.talk = 0;
  }
  function showTranscript(s) { if (transcript) transcript.textContent = s; }

  // ------------------------------------------------------------------ UI pages (pet_ui.cc)
  let hits = [];         // {x, y, w, h, tap} or {cx, cy, r, tap}, rebuilt every frame
  let drags = [];        // {x, y, w, h, start(px,py), move(px,py), end()}
  function hitRect(x, y, w, h, tap, id) { hits.push({ x, y, w, h, tap, id }); }
  function hitCircle(cx, cy, r, tap, id) { hits.push({ cx, cy, r, tap, id }); }
  let pressedId = null;

  function accent() { return theme().eye; }
  function button(label, x, y, w, h, tap, opts) {
    const id = "b:" + label + ":" + x + ":" + y;
    const a = accent(), on = pressedId === id;
    rr(x - w / 2, y - h / 2, w, h, h / 2);
    ctx.fillStyle = css(a, opts && opts.selected ? 0.75 : on ? 0.7 : 0.2); ctx.fill();
    ctx.lineWidth = 2; ctx.strokeStyle = css(a, 0.6); ctx.stroke();
    text(label, x, y + 1, (opts && opts.size) || 22, "#fff", 600);
    hitRect(x - w / 2, y - h / 2, w, h, tap, id);
  }
  function backArrow(target, right) {
    const x = right ? W - 35 : 35, id = "back";
    ctx.beginPath();
    const d = right ? -1 : 1;
    ctx.moveTo(x + 7 * d, C - 13); ctx.lineTo(x - 7 * d, C); ctx.lineTo(x + 7 * d, C + 13);
    ctx.strokeStyle = pressedId === id ? "rgba(255,255,255,0.4)" : "rgba(255,255,255,0.8)";
    ctx.lineWidth = 5; ctx.lineCap = "round"; ctx.lineJoin = "round"; ctx.stroke();
    hitRect(right ? W - 64 : 6, C - 48, 58, 96, () => { sfx("pop"); show(target); }, id);
  }
  function toast(msg, ms) { toastMsg = msg; toastUntil = now() + (ms || 2600); say(msg); }
  let toastMsg = "", toastUntil = 0;

  // Honeycomb (core/honeycomb.cc): rows of 3 and 2, the last row full if possible.
  function honeycomb(count, pitch, maxD, fitR) {
    const rowsOf = (first) => { const r = []; let w = first, n = count; while (n > 0) { r.push(Math.min(w, n)); n -= r[r.length - 1]; w = w === 3 ? 2 : 3; } return r; };
    const full = (r, first) => r[r.length - 1] === (r.length % 2 ? first : first === 3 ? 2 : 3);
    let rows = rowsOf(3);
    if (!full(rows, 3) && full(rowsOf(2), 2)) rows = rowsOf(2);
    const step = Math.round(pitch * 0.8660254), out = [];
    rows.forEach((n, r) => {
      for (let i = 0; i < n; i++) {
        const x = ((2 * i - (n - 1)) * pitch) / 2, y = ((2 * r - (rows.length - 1)) * step) / 2;
        const d = fitR ? clamp(2 * (fitR - Math.hypot(x, y)), maxD * 0.6, maxD) : maxD;
        out.push({ x, y, d });
      }
    });
    return out;
  }
  let galleryOpened = 0;
  function popOffset(i) {
    if (reduced) return 0;
    const e = clamp((now() - galleryOpened - i * 25) / 260, 0, 1);
    return 36 * Math.pow(1 - e, 3);
  }

  // App icons, drawn from shapes like DrawAppIcon (k scales a 100 px design).
  const APPS = [
    { icon: "clock", screen: "clock", bg: 0xf2f2f7, name: "Clock" },
    { icon: "alarm", screen: "alarm", bg: 0xff9f0a, name: "Alarm" },
    { icon: "timer", screen: "timer", bg: 0x30d158, name: "Timer" },
    { icon: "pomodoro", screen: "pomodoro", bg: 0xffe3d6, name: "Pomodoro" },
    { icon: "dice", screen: "dice", bg: 0x0a84ff, name: "Dice" },
    { icon: "coin", screen: "coin", bg: 0xffd60a, name: "Coin flip" },
    { icon: "ttt", screen: "ttt", bg: 0xbf5af2, name: "Tic-tac-toe" },
    { icon: "settings", screen: "settings", bg: 0x8e8e93, name: "Settings" },
  ];
  function deco(cx, cy, w, h, color, r) { rr(cx - w / 2, cy - h / 2, w, h, r); ctx.fillStyle = css(color); ctx.fill(); }
  function ring(cx, cy, d, lw, color) { circle(cx, cy, d / 2 - lw / 2); ctx.lineWidth = lw; ctx.strokeStyle = css(color); ctx.stroke(); }
  function bell(cx, cy, s, color) {
    ctx.save(); ctx.translate(cx, cy); ctx.scale(s, s);
    ctx.beginPath();
    ctx.moveTo(-17, 12); ctx.quadraticCurveTo(-14, 6, -14, -4); ctx.quadraticCurveTo(-13, -19, 0, -20);
    ctx.quadraticCurveTo(13, -19, 14, -4); ctx.quadraticCurveTo(14, 6, 17, 12); ctx.closePath();
    ctx.fillStyle = css(color); ctx.fill();
    circle(0, 17, 5); ctx.fill();
    circle(0, -22, 3.5); ctx.fill();
    ctx.restore();
  }
  function gear(cx, cy, s, color) {
    ctx.save(); ctx.translate(cx, cy); ctx.scale(s, s);
    ctx.fillStyle = css(color);
    for (let i = 0; i < 8; i++) { ctx.save(); ctx.rotate((i * Math.PI) / 4); rr(-5, -22, 10, 12, 2); ctx.fill(); ctx.restore(); }
    circle(0, 0, 15); ctx.fill();
    circle(0, 0, 6.5); ctx.fillStyle = css(0x8e8e93); ctx.fill();
    ctx.restore();
  }
  function drawAppIcon(kind, cx, cy, d) {
    const k = (v) => (v * d) / 100;
    switch (kind) {
      case "clock":
        ring(cx, cy, k(78), k(4), 0xd1d1d6);
        deco(cx, cy - k(14), k(7), k(32), 0x1c1c1e, k(4));
        deco(cx + k(10), cy, k(24), k(7), 0x1c1c1e, k(4));
        deco(cx, cy + k(12), k(3), k(30), 0xff3b30, k(2));
        circle(cx, cy, k(5)); ctx.fillStyle = css(0xff3b30); ctx.fill();
        break;
      case "alarm": bell(cx, cy + k(2), d / 60, 0xffffff); break;
      case "timer":
        ring(cx, cy + k(6), k(56), k(6), 0xffffff);
        deco(cx, cy - k(28), k(14), k(9), 0xffffff, k(3));
        deco(cx, cy - k(2), k(6), k(20), 0xffffff, k(3));
        break;
      case "pomodoro":
        ctx.beginPath(); ctx.ellipse(cx, cy + k(6), k(30), k(27), 0, 0, Math.PI * 2); ctx.fillStyle = css(0xff3b30); ctx.fill();
        ctx.beginPath(); ctx.ellipse(cx - k(9), cy - k(20), k(13), k(5), 0, 0, Math.PI * 2); ctx.fillStyle = css(0x34c759); ctx.fill();
        ctx.beginPath(); ctx.ellipse(cx + k(9), cy - k(20), k(13), k(5), 0, 0, Math.PI * 2); ctx.fill();
        deco(cx, cy - k(26), k(6), k(14), 0x248a3d, k(3));
        ctx.beginPath(); ctx.ellipse(cx - k(12), cy - k(2), k(5), k(7), 0, 0, Math.PI * 2); ctx.fillStyle = css(0xff8a80); ctx.fill();
        break;
      case "dice":
        deco(cx, cy, k(54), k(54), 0xffffff, k(12));
        for (const [x, y] of [[-14, -14], [14, -14], [0, 0], [-14, 14], [14, 14]]) { circle(cx + k(x), cy + k(y), k(5.5)); ctx.fillStyle = css(0x0a84ff); ctx.fill(); }
        break;
      case "coin":
        ring(cx, cy, k(66), k(5), 0xc79a00);
        text("1", cx, cy + 1, k(30), css(0x9a7300), 800);
        break;
      case "ttt": {
        const g = k(19);
        for (const i of [-1, 1]) { deco(cx + (i * g) / 2, cy, k(5), 3 * g, 0xffffff, k(3)); deco(cx, cy + (i * g) / 2, 3 * g, k(5), 0xffffff, k(3)); }
        text("x", cx - g, cy - g, k(16), "#fff", 800);
        ring(cx, cy, k(13), k(3), 0xffffff);
        text("x", cx + g, cy + g, k(16), "#fff", 800);
        break;
      }
      case "settings": gear(cx, cy, d / 60, 0xffffff); break;
    }
  }
  function drawApps() {
    const slots = honeycomb(APPS.length, 116, 100, 225);
    slots.forEach((s, i) => {
      const a = APPS[i], cx = C + s.x, cy = C + s.y + popOffset(i), id = "app" + i;
      circle(cx, cy, s.d / 2);
      ctx.fillStyle = css(a.bg, pressedId === id ? 0.6 : 1); ctx.fill();
      drawAppIcon(a.icon, cx, cy, s.d);
      hitCircle(cx, cy, s.d / 2, () => { sfx("pop"); show(a.screen); }, id);
    });
    backArrow("eyes", false);
  }
  function drawThemeIcon(t, cx, cy, d, worn) {
    const k = (v) => (v * d) / 100;
    circle(cx, cy, d / 2); ctx.fillStyle = css(0x1c1c1e); ctx.fill();
    ctx.lineWidth = worn ? 5 : 2; ctx.strokeStyle = worn ? "#fff" : css(t.eye, 0.4);
    circle(cx, cy, d / 2 - ctx.lineWidth / 2); ctx.stroke();
    const ew = k(22 * t.size), eh = k(32 * t.size), r = Math.min(ew / 2, k(9 * t.round));
    for (const side of [-1, 1]) {
      deco(cx + side * k(18), cy - k(6), ew, eh, t.eye, r);
      ctx.beginPath(); ctx.ellipse(cx + side * k(24), cy + k(20), k(7), k(3.5), 0, 0, Math.PI * 2);
      ctx.fillStyle = css(t.accent, 0.5); ctx.fill();
    }
    if (t.ribbon) {
      for (const x of [14, 28]) { ctx.beginPath(); ctx.ellipse(cx + k(x), cy - k(34), k(7), k(6), 0, 0, Math.PI * 2); ctx.fillStyle = css(t.accent); ctx.fill(); }
      circle(cx + k(21), cy - k(34), k(3.5)); ctx.fill();
    }
  }
  function drawThemes() {
    const slots = honeycomb(THEMES.length, 116, 100, 225);
    slots.forEach((s, i) => {
      const t = THEMES[i], cx = C + s.x, cy = C + s.y + popOffset(i), id = "theme" + i;
      ctx.globalAlpha = pressedId === id ? 0.6 : 1;
      drawThemeIcon(t, cx, cy, s.d, i === st.theme);
      ctx.globalAlpha = 1;
      hitCircle(cx, cy, s.d / 2, () => {
        show("eyes");
        st.theme = i;
        sfx("sparkle");
        react("happy", 900);
        say("Theme " + t.name);
      }, id);
    });
    backArrow("eyes", true);
  }

  // ---- clock
  function localNow() {
    const d = new Date(Date.now() + st.clockShift);
    return new Date(d.getTime() + d.getTimezoneOffset() * 60000 + st.tz * 60000);  // fields = bot local time
  }
  const pad = (n) => String(n).padStart(2, "0");
  const DAYS = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];
  const MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
  function drawClock() {
    const d = localNow();
    if (st.alarmOn) text(`⏰ ${pad(st.alarmH)}:${pad(st.alarmM)}`, C, C - 150, 22, "#999", 600);
    text(`${pad(d.getHours())}:${pad(d.getMinutes())}`, C, C - 30, 108, css(accent()), 700);
    text(`${DAYS[d.getDay()]} ${d.getDate()} ${MONTHS[d.getMonth()]}`, C, C + 60, 24, "#fff", 500);
    // battery
    rr(C - 52, C + 108, 34, 18, 4); ctx.strokeStyle = "#fff"; ctx.lineWidth = 2.5; ctx.stroke();
    rr(C - 48, C + 112, 26, 10, 2); ctx.fillStyle = "#fff"; ctx.fill();
    rr(C - 16, C + 113, 3, 8, 1); ctx.fill();
    text("99%", C + 18, C + 118, 26, "#fff", 600);
    hitRect(70, 70, 326, 326, () => show("eyes"), "clockface");
    backArrow(st.clockFrom, false);
  }

  // ---- rollers (lv_roller): drag to scroll, snaps to a row
  const rollers = {};
  function roller(id, items, x, y, w, rows, rowH, size, sel) {
    let r = rollers[id];
    if (!r || r.n !== items.length) r = rollers[id] = { pos: sel, n: items.length, drag: null, target: sel };
    if (!r.drag) r.pos += (r.target - r.pos) * 0.3;
    const top = y - (rows * rowH) / 2;
    ctx.save();
    ctx.beginPath(); ctx.rect(x - w / 2, top, w, rows * rowH); ctx.clip();
    rr(x - w / 2, y - rowH / 2, w, rowH, 6); ctx.fillStyle = css(accent(), 0.4); ctx.fill();
    const first = Math.floor(r.pos) - Math.ceil(rows / 2) - 1;
    for (let i = first; i <= first + rows + 3; i++) {
      if (i < 0 || i >= items.length) continue;
      const yy = y + (i - r.pos) * rowH;
      const isSel = Math.round(r.pos) === i;
      text(items[i], x, yy + 1, size, isSel ? "#fff" : "#888", isSel ? 700 : 500);
    }
    ctx.restore();
    drags.push({
      x: x - w / 2, y: top, w, h: rows * rowH,
      start: (px, py) => { r.drag = { y0: py, p0: r.pos }; },
      move: (px, py) => { r.pos = clamp(r.drag.p0 - (py - r.drag.y0) / rowH, 0, items.length - 1); },
      end: () => { r.drag = null; r.target = clamp(Math.round(r.pos), 0, items.length - 1); },
    });
    return Math.round(r.target);
  }
  function rollerValue(id) { return rollers[id] ? Math.round(rollers[id].target) : 0; }

  const HOURS = Array.from({ length: 24 }, (_, i) => pad(i));
  const MINS = Array.from({ length: 60 }, (_, i) => pad(i));

  // ---- alarm
  let alarmEditOn = false;
  function drawAlarm() {
    text("⏰ Alarm", C, 62, 24, css(accent()), 700);
    roller("ah", HOURS, C - 58, C - 40, 96, 3, 46, 32, st.alarmH);
    roller("am", MINS, C + 58, C - 40, 96, 3, 46, 32, st.alarmM);
    text(":", C, C - 42, 32, "#fff", 700);
    button(alarmEditOn ? "Alarm: on" : "Alarm: off", C, C + 78, 220, 54, () => { alarmEditOn = !alarmEditOn; });
    button("Save", C, W - 68, 150, 56, () => {
      st.alarmOn = alarmEditOn; st.alarmH = rollerValue("ah"); st.alarmM = rollerValue("am");
      sfx("happy");
      show("clock");
      say(st.alarmOn ? `Alarm set for ${pad(st.alarmH)}:${pad(st.alarmM)}` : "Alarm off");
    });
    backArrow("apps", false);
  }

  // ---- timer, pomodoro and the big countdown
  const timer = { ms: 0, running: false, startedAt: 0, countdown: false };
  const pomo = { focus: 30, brk: 10, preset: 0, running: false, phase: "focus", round: 1, endsAt: 0, left: 30 * 60000 };
  let owner = "";  // "timer" | "pomo" while the countdown screen runs
  function timerShown(t) {
    if (!timer.running) return timer.ms;
    const e = t - timer.startedAt;
    return timer.countdown ? Math.max(0, timer.ms - e) : timer.ms + e;
  }
  function fmt(ms, up) {
    const s = Math.floor((ms + (up ? 0 : 999)) / 1000);
    return s >= 3600 ? `${Math.floor(s / 3600)}:${pad(Math.floor(s / 60) % 60)}:${pad(s % 60)}` : `${pad(Math.floor(s / 60))}:${pad(s % 60)}`;
  }
  function drawTimer(t) {
    text(timer.countdown ? "Timer" : "Stopwatch", C, 64, 24, css(accent()), 700);
    text(fmt(timerShown(t), !timer.countdown), C, C - 62, 64, "#fff", 700);
    const add = (min) => () => { timer.ms += min * 60000; timer.countdown = true; };
    button("+1 min", C - 110, C + 18, 104, 54, add(1), { size: 20 });
    button("+5 min", C, C + 18, 104, 54, add(5), { size: 20 });
    button("Reset", C + 110, C + 18, 104, 54, () => { timer.ms = 0; timer.running = false; timer.countdown = false; if (owner === "timer") owner = ""; }, { size: 20 });
    button(timer.running ? "Pause" : "Start", C, C + 100, 190, 62, () => {
      if (timer.running) { timer.ms = timerShown(now()); timer.running = false; }
      else { timer.running = true; timer.startedAt = now(); owner = "timer"; show("countdown"); }
    });
    backArrow("apps", false);
  }
  const PRESETS = [[30, 10], [40, 10], [50, 10]];
  function pomoLeft(t) { return pomo.running ? Math.max(0, pomo.endsAt - t) : pomo.left; }
  function drawPomodoro(t) {
    text("Pomodoro", C, 58, 24, css(accent()), 700);
    PRESETS.forEach(([f, b], i) => button(`${f}/${b}`, C + (i - 1) * 116, C - 100, 108, 54, () => {
      if (pomo.running) return;
      pomo.preset = i; pomo.focus = f; pomo.brk = b; pomo.phase = "focus"; pomo.round = 1; pomo.left = f * 60000; sfx("pop");
    }, { selected: pomo.preset === i, size: 20 }));
    text(fmt(pomoLeft(t)), C, C - 18, 64, "#fff", 700);
    text(`${pomo.phase === "focus" ? "Focus" : "Break"} - round ${pomo.round}`, C, C + 34, 20, "#aaa", 500);
    button(pomo.running ? "Pause" : "Start", C - 62, C + 105, 150, 60, () => {
      if (pomo.running) { pomo.left = pomoLeft(now()); pomo.running = false; }
      else { pomo.running = true; pomo.endsAt = now() + pomo.left; owner = "pomo"; show("countdown"); }
    });
    button("Reset", C + 85, C + 105, 110, 60, () => {
      pomo.running = false; pomo.phase = "focus"; pomo.round = 1; pomo.left = pomo.focus * 60000; if (owner === "pomo") owner = "";
    });
    backArrow("apps", false);
  }
  function tickClocks(t) {
    if (timer.running && timer.countdown && timerShown(t) <= 0) {
      timer.running = false; timer.ms = 0; timer.countdown = false; owner = "";
      ring_("Time's up!");
    }
    if (pomo.running && pomoLeft(t) <= 0) {
      pomo.phase = pomo.phase === "focus" ? "break" : "focus";
      if (pomo.phase === "focus") pomo.round++;
      pomo.endsAt = t + (pomo.phase === "focus" ? pomo.focus : pomo.brk) * 60000;
      sfx("happy");
      toast(pomo.phase === "focus" ? "Back to focus!" : "Break time!");
    }
    // The daily alarm
    if (st.alarmOn) {
      const d = localNow();
      const key = `${d.getDate()}-${d.getHours()}-${d.getMinutes()}`;
      if (d.getHours() === st.alarmH && d.getMinutes() === st.alarmM && alarmFired !== key) { alarmFired = key; ring_("Wake up!"); }
    }
  }
  let alarmFired = "", ringText = "", ringUntil = 0;
  function ring_(msg) { ringText = msg; ringUntil = now() + 60000; touched(); show("ring"); sfx("alarm"); }
  function drawCountdown(t) {
    const isTimer = owner === "timer";
    const left = isTimer ? timerShown(t) : pomoLeft(t);
    const paused = isTimer ? !timer.running : !pomo.running;
    text(isTimer ? (timer.countdown ? "Timer" : "Stopwatch") : pomo.phase === "focus" ? `Focus ${pomo.round}` : "Break", C, 96, 26, "#aaa", 600);
    ctx.globalAlpha = paused ? 0.45 : 1;
    const warn = !isTimer || timer.countdown ? left < 30000 : false;
    text(fmt(left, isTimer && !timer.countdown), C, C - 10, 120, warn ? css(accent()) : "#fff", 700);
    ctx.globalAlpha = 1;
    const icon = (x, kind, tap) => {
      const id = "cd" + kind;
      circle(x, C + 128, 38); ctx.fillStyle = css(accent(), pressedId === id ? 0.7 : 0.25); ctx.fill();
      ctx.fillStyle = "#fff";
      if (kind === "stop") ctx.fillRect(x - 13, C + 115, 26, 26);
      else if (paused) { ctx.beginPath(); ctx.moveTo(x - 9, C + 113); ctx.lineTo(x + 15, C + 128); ctx.lineTo(x - 9, C + 143); ctx.fill(); }
      else { ctx.fillRect(x - 12, C + 114, 8, 28); ctx.fillRect(x + 4, C + 114, 8, 28); }
      hitCircle(x, C + 128, 38, tap, id);
    };
    icon(C - 56, "pause", () => {
      const n = now();
      if (isTimer) { if (timer.running) { timer.ms = timerShown(n); timer.running = false; } else { timer.running = true; timer.startedAt = n; } }
      else if (pomo.running) { pomo.left = pomoLeft(n); pomo.running = false; } else { pomo.running = true; pomo.endsAt = n + pomo.left; }
    });
    icon(C + 56, "stop", () => {
      if (isTimer) { timer.running = false; timer.ms = 0; timer.countdown = false; }
      else { pomo.running = false; pomo.phase = "focus"; pomo.round = 1; pomo.left = pomo.focus * 60000; }
      owner = ""; show("eyes");
    });
  }
  function drawRing(t) {
    const d = localNow();
    ctx.globalAlpha = Math.floor(t / 500) % 2 ? 0.3 : 1;
    text(`${pad(d.getHours())}:${pad(d.getMinutes())}`, C, C - 70, 64, css(accent()), 700);
    ctx.globalAlpha = 1;
    text(ringText, C, C - 10, 30, "#fff", 700);
    button("Stop", C - 88, C + 80, 160, 64, () => { ringUntil = 0; show("eyes"); react("joy", 1500); });
    button("Snooze", C + 88, C + 80, 160, 64, () => { ringUntil = 0; show("eyes"); react("sleepy", 2000); toast("Snoozed for 5 minutes"); });
    if (t > ringUntil) show("eyes");
    if (Math.floor(t / 1600) !== Math.floor((t - 16) / 1600)) sfx("alarm");
  }

  // ---- dice, coin, tic-tac-toe
  const dice = { face: 5, until: 0, next: 0 };
  const PIPS = { 1: [6], 2: [0, 5], 3: [0, 6, 5], 4: [0, 1, 4, 5], 5: [0, 1, 4, 5, 6], 6: [0, 1, 2, 3, 4, 5] };
  const PIP_XY = [[45, 45], [135, 45], [45, 90], [135, 90], [45, 135], [135, 135], [90, 90]];
  function roll() { if (dice.until > now()) return; dice.until = now() + 700; sfx("boing"); }
  function drawDice(t) {
    if (t < dice.until && t > dice.next) { dice.face = 1 + Math.floor(rand() * 6); dice.next = t + 70; }
    const rolling = t < dice.until;
    const jig = rolling && !reduced ? Math.sin(t / 30) * 6 : 0;
    const x0 = C - 90 + jig, y0 = C - 120;
    rr(x0, y0, 180, 180, 32); ctx.fillStyle = css(accent()); ctx.fill();
    for (const p of PIPS[dice.face]) { circle(x0 + PIP_XY[p][0], y0 + PIP_XY[p][1], 19); ctx.fillStyle = "#000"; ctx.fill(); }
    text(rolling ? "Rolling…" : "Shake or tap to roll", C, C + 94, 26, "#fff", 500);
    hitRect(70, 70, 326, 326, roll, "dicearea");
    backArrow("apps", false);
  }
  const coin = { heads: true, until: 0 };
  function drawCoin(t) {
    const flipping = t < coin.until;
    const sx = flipping && !reduced ? Math.abs(Math.cos((coin.until - t) / 60)) : 1;
    ctx.save(); ctx.translate(C, C - 30); ctx.scale(Math.max(0.05, sx), 1);
    circle(0, 0, 95); ctx.fillStyle = css(0xffc93c); ctx.fill();
    circle(0, 0, 78); ctx.lineWidth = 6; ctx.strokeStyle = css(0xc79a00); ctx.stroke();
    text(coin.heads ? "H" : "T", 0, 2, 72, css(0x8a6400), 800);
    ctx.restore();
    text(flipping ? "Flipping…" : coin.heads ? "Heads" : "Tails", C, C + 106, 30, "#fff", 700);
    hitRect(70, 70, 326, 326, () => {
      if (flipping) return;
      coin.until = now() + 900; sfx("chirp");
      setTimeout(() => { coin.heads = rand() < 0.5; sfx("pop"); }, 900);
    }, "coinarea");
    backArrow("apps", false);
  }
  const ttt = { b: Array(9).fill(""), status: "Your turn (X)", over: false, busy: false, youStart: true };
  const LINES = [[0, 1, 2], [3, 4, 5], [6, 7, 8], [0, 3, 6], [1, 4, 7], [2, 5, 8], [0, 4, 8], [2, 4, 6]];
  const winner = (b) => { for (const [a, c, d] of LINES) if (b[a] && b[a] === b[c] && b[a] === b[d]) return b[a]; return b.every(Boolean) ? "draw" : ""; };
  function minimax(b, me) {
    const w = winner(b);
    if (w === "O") return { s: 1 }; if (w === "X") return { s: -1 }; if (w === "draw") return { s: 0 };
    let best = { s: me === "O" ? -2 : 2, m: -1 };
    for (let i = 0; i < 9; i++) if (!b[i]) {
      b[i] = me; const r = minimax(b, me === "O" ? "X" : "O"); b[i] = "";
      if ((me === "O" && r.s > best.s) || (me === "X" && r.s < best.s)) best = { s: r.s, m: i };
    }
    return best;
  }
  function tttFinish() {
    const w = winner(ttt.b);
    if (!w) return false;
    ttt.over = true;
    if (w === "O") { ttt.status = "I win! Tap to play again"; react("laugh", 2500); sfx("giggle"); }
    else if (w === "X") { ttt.status = "You win! Tap to play again"; react("cry", 2800); sfx("sad"); }
    else { ttt.status = "Draw! Tap to play again"; react("mischief", 1500); sfx("pop"); }
    return true;
  }
  function tttReset() {
    ttt.b = Array(9).fill(""); ttt.over = false; ttt.youStart = !ttt.youStart;
    ttt.status = ttt.youStart ? "Your turn (X)" : "My turn…";
    if (!ttt.youStart) { ttt.busy = true; setTimeout(tttBot, 500); }
  }
  function tttBot() {
    const free = ttt.b.map((v, i) => (v ? -1 : i)).filter((i) => i >= 0);
    const m = ttt.b.every((v) => !v) ? [0, 2, 4, 6, 8][Math.floor(rand() * 5)] : minimax(ttt.b, "O").m;
    ttt.b[m >= 0 ? m : free[0]] = "O"; sfx("pop"); ttt.busy = false;
    if (!tttFinish()) ttt.status = "Your turn (X)";
  }
  function drawTtt() {
    text(ttt.status, C, 54, 22, "#fff", 600);
    const cell = 96, gap = 10, x0 = C - (3 * cell + 2 * gap) / 2, y0 = C - (3 * cell + 2 * gap) / 2 + 14;
    for (let i = 0; i < 9; i++) {
      const x = x0 + (i % 3) * (cell + gap), y = y0 + Math.floor(i / 3) * (cell + gap);
      rr(x, y, cell, cell, 16); ctx.fillStyle = css(accent(), 0.08); ctx.fill();
      ctx.lineWidth = 2; ctx.strokeStyle = css(accent(), 0.6); ctx.stroke();
      const cx = x + cell / 2, cy = y + cell / 2;
      ctx.lineWidth = 8; ctx.lineCap = "round";
      if (ttt.b[i] === "X") {
        ctx.strokeStyle = "#fff"; ctx.beginPath();
        ctx.moveTo(cx - 22, cy - 22); ctx.lineTo(cx + 22, cy + 22); ctx.moveTo(cx + 22, cy - 22); ctx.lineTo(cx - 22, cy + 22); ctx.stroke();
      } else if (ttt.b[i] === "O") { ctx.strokeStyle = css(accent()); circle(cx, cy, 24); ctx.stroke(); }
      hitRect(x, y, cell, cell, () => {
        if (ttt.over) { tttReset(); return; }
        if (ttt.busy || ttt.b[i]) return;
        ttt.b[i] = "X"; sfx("pop");
        if (tttFinish()) return;
        ttt.busy = true; ttt.status = "My turn…";
        setTimeout(tttBot, 450);
      }, "ttt" + i);
    }
    backArrow("apps", false);
  }

  // ---- settings (a scrolling column) and its sub-pages
  const set = { scroll: 0, target: 0, drag: null };
  const SLEEP = [1, 3, 5, 10, 30, 60], NAP = [0, 1, 5, 10, 30, 60];
  function tzLabel(m) { if (!m) return "UTC"; const a = Math.abs(m); return `UTC${m > 0 ? "+" : "-"}${Math.floor(a / 60)}${a % 60 ? ":" + pad(a % 60) : ""}`; }
  function slider(label, value, y, onChange, id) {
    text(label, C, y - 18, 20, "#fff", 600);
    const x0 = C - 130, w = 260, yy = y + 16;
    rr(x0, yy - 8, w, 16, 8); ctx.fillStyle = "#333"; ctx.fill();
    const f = (value - 5) / 95;
    rr(x0, yy - 8, w * f, 16, 8); ctx.fillStyle = css(accent()); ctx.fill();
    circle(x0 + w * f, yy, 14); ctx.fillStyle = "#fff"; ctx.fill();
    drags.push({
      x: x0 - 16, y: yy - 24, w: w + 32, h: 48, horizontal: true,
      start: (px) => onChange(clamp(5 + ((px - x0) / w) * 95, 5, 100)),
      move: (px) => onChange(clamp(5 + ((px - x0) / w) * 95, 5, 100)),
      end: () => {},
    });
  }
  function drawSettings() {
    set.scroll += (set.target - set.scroll) * (set.drag ? 1 : 0.25);
    const rows = [];
    let y = 82 - set.scroll;
    const add = (h, fn) => { rows.push([y + h / 2, fn]); y += h + 14; };
    add(30, (cy) => text("DeskBot settings", C, cy, 24, css(accent()), 700));
    add(70, (cy) => slider("Brightness", st.brightness, cy, (v) => (st.brightness = Math.round(v)), "br"));
    add(70, (cy) => slider("Volume", st.volume, cy, (v) => (st.volume = Math.round(v)), "vol"));
    const btn = (label, fn) => add(70, (cy) => button(label, C, cy, 300, 70, fn));
    btn(st.sound ? "Sound: on" : "Sound: off", () => setSound(!st.sound));
    btn("Rotate: 90°", () => toast("On the real bot this turns the screen to suit how it stands"));
    btn(st.mouth ? "Mouth: on" : "Mouth: off", () => { st.mouth = !st.mouth; });
    btn(`Sleep after: ${st.sleepMin} min`, () => { st.sleepMin = SLEEP[(SLEEP.indexOf(st.sleepMin) + 1) % SLEEP.length]; toast("Here a minute of sleep is 10 seconds"); });
    btn(st.napMin ? `Wake after: ${st.napMin} min` : "Wake after: never", () => { st.napMin = NAP[(NAP.indexOf(st.napMin) + 1) % NAP.length]; });
    btn("Set time", () => show("settime"));
    btn(`Time zone: ${tzLabel(st.tz)}`, () => show("timezone"));
    btn("Wi-Fi setup", () => toast("On the real bot this opens a hotspot to join your Wi-Fi"));
    btn("Muse: pair", () => toast("On the real bot this pairs with the Muse app over Bluetooth"));
    const maxScroll = Math.max(0, y + set.scroll - W + 120);
    // Only rows in view are drawn and clickable.
    for (const [cy, fn] of rows) if (cy > -60 && cy < W + 60) fn(cy);
    drags.push({
      x: 0, y: 0, w: W, h: W, scroll: true,
      start: (px, py) => { set.drag = { y0: py, s0: set.target }; },
      move: (px, py) => { set.target = clamp(set.drag.s0 - (py - set.drag.y0), -40, maxScroll + 40); },
      end: () => { set.drag = null; set.target = clamp(set.target, 0, maxScroll); },
    });
    backArrow("apps", false);
  }
  const TZ = [[-720, "Baker Island"], [-660, "Pago Pago"], [-600, "Honolulu"], [-570, "Marquesas"], [-540, "Anchorage"],
    [-480, "Los Angeles"], [-420, "Denver"], [-360, "Chicago"], [-300, "New York"], [-240, "Santiago"], [-210, "St. John's"],
    [-180, "Sao Paulo"], [-120, "South Georgia"], [-60, "Azores"], [0, "London"], [60, "Paris"], [120, "Cairo"], [180, "Moscow"],
    [210, "Tehran"], [240, "Dubai"], [270, "Kabul"], [300, "Karachi"], [330, "Delhi"], [345, "Kathmandu"], [360, "Dhaka"],
    [390, "Yangon"], [420, "Bangkok"], [480, "Singapore"], [525, "Eucla"], [540, "Tokyo"], [570, "Adelaide"], [600, "Sydney"],
    [630, "Lord Howe"], [660, "Noumea"], [720, "Auckland"], [765, "Chatham"], [780, "Tonga"], [840, "Kiritimati"]];
  function nearestTz(m) { let b = 0; TZ.forEach(([o], i) => { if (Math.abs(o - m) < Math.abs(TZ[b][0] - m)) b = i; }); return b; }
  function drawTimeZone() {
    text("Time zone", C, 62, 24, css(accent()), 700);
    roller("tz", TZ.map(([o, c]) => `${tzLabel(o)}  ${c}`), C, C + 4, 300, 4, 46, 22, nearestTz(st.tz));
    button("Save", C, W - 68, 150, 56, () => { st.tz = TZ[rollerValue("tz")][0]; sfx("happy"); show("clock"); });
    backArrow("settings", false);
  }
  function drawSetTime() {
    const d = localNow();
    text("Set time", C, 62, 24, css(accent()), 700);
    roller("sh", HOURS, C - 58, C - 40, 96, 3, 46, 32, d.getHours());
    roller("sm", MINS, C + 58, C - 40, 96, 3, 46, 32, d.getMinutes());
    text(":", C, C - 42, 32, "#fff", 700);
    text(`${DAYS[d.getDay()]} ${d.getDate()} ${MONTHS[d.getMonth()]} ${d.getFullYear()}`, C, C + 70, 22, "#aaa", 500);
    button("Save", C, W - 68, 150, 56, () => {
      const cur = localNow();
      const want = new Date(cur); want.setHours(rollerValue("sh"), rollerValue("sm"), cur.getSeconds());
      st.clockShift += want - cur;
      sfx("happy"); show("clock");
    });
    backArrow("settings", false);
  }

  // ------------------------------------------------------------------ navigation
  const NAMES = { eyes: "Face", apps: "Apps", themes: "Themes", clock: "Clock", alarm: "Alarm", timer: "Timer",
    pomodoro: "Pomodoro", dice: "Dice", coin: "Coin flip", ttt: "Tic-tac-toe", settings: "Settings",
    timezone: "Time zone", settime: "Set time", countdown: "Countdown", ring: "Ringing" };
  function show(s) {
    if (s === st.screen) return;
    if (s === "clock" && st.screen !== "clock") st.clockFrom = st.screen === "apps" ? "apps" : "eyes";
    if (s === "apps" || s === "themes") galleryOpened = now();
    if (s === "alarm") { alarmEditOn = st.alarmOn; rollers.ah = rollers.am = undefined; }
    if (s === "timezone") rollers.tz = undefined;
    if (s === "settime") rollers.sh = rollers.sm = undefined;
    if (s === "settings" && st.screen === "apps") set.scroll = set.target = 0;
    if (s === "ttt" && (ttt.over || ttt.b.every((v) => !v))) { ttt.youStart = !ttt.youStart; tttReset(); }
    st.screen = s;
    say(NAMES[s] || s);
    canvas.setAttribute("aria-label", "DeskBot screen: " + (NAMES[s] || s));
  }
  function swipe(dir) {
    touched();
    const s = st.screen;
    if (s === "eyes") {
      if (talk.state) return;
      if (dir === "left") { sfx("pop"); show("apps"); }
      else if (dir === "right") { sfx("pop"); show("themes"); }
      else if (dir === "up") { sfx("pop"); show("clock"); }
      else if (dir === "down") lookAt(0, 1, 900);
      return;
    }
    let to = "";
    if (s === "apps" && dir === "right") to = "eyes";
    else if (s === "themes" && dir === "left") to = "eyes";
    else if (s === "clock" && (dir === "down" || dir === "right")) to = st.clockFrom;
    else if (dir === "right" && ["alarm", "timer", "pomodoro", "dice", "coin", "ttt"].includes(s)) to = "apps";
    if (to) { sfx("pop"); show(to); }
  }

  // ------------------------------------------------------------------ touch (touch_gesture.cc)
  const g = { down: false, x0: 0, y0: 0, x: 0, y: 0, t0: 0, path: 0, petPath: 0, rev: 0, lsx: 0, lsy: 0,
    long: false, drag: null, maxDisp: 0, lastTapAt: 0, lastTapX: 0, lastTapY: 0, onFace: false };
  function toScreen(e) {
    const r = canvas.getBoundingClientRect();
    return [((e.clientX - r.left) / r.width) * W, ((e.clientY - r.top) / r.height) * W];
  }
  function hitAt(x, y) {
    for (let i = hits.length - 1; i >= 0; i--) {
      const h = hits[i];
      if (h.r !== undefined ? Math.hypot(x - h.cx, y - h.cy) <= h.r : x >= h.x && x <= h.x + h.w && y >= h.y && y <= h.y + h.h) return h;
    }
    return null;
  }
  function dragAt(x, y) {
    let scroll = null;
    for (const d of drags) {
      if (x < d.x || x > d.x + d.w || y < d.y || y > d.y + d.h) continue;
      if (!d.scroll) return d;
      scroll = d;
    }
    return scroll;
  }
  canvas.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    canvas.setPointerCapture(e.pointerId);
    ensureAudio();
    if (audio && audio.state === "suspended") audio.resume();
    const [x, y] = toScreen(e);
    Object.assign(g, { down: true, x0: x, y0: y, x, y, t0: now(), maxDisp: 0, path: 0, petPath: 0, rev: 0, lsx: 0, lsy: 0, long: false, drag: null, onFace: st.screen === "eyes" });
    const h = hitAt(x, y);
    pressedId = h ? h.id : null;
    const d = !h || st.screen === "settings" ? dragAt(x, y) : null;
    if (d) { g.drag = d; if (!d.scroll) d.start(x, y); }
    if (g.onFace && eyes.base !== "asleep") lastTouch = now();  // a tap wakes it (surprised)
    canvas.focus({ preventScroll: true });
  });
  canvas.addEventListener("pointermove", (e) => {
    if (!g.down) return;
    const [x, y] = toScreen(e);
    const dx = x - g.x, dy = y - g.y;
    g.path += Math.hypot(dx, dy); g.petPath += Math.hypot(dx, dy);
    const sx = Math.abs(dx) > 6 ? Math.sign(dx) : 0, sy = Math.abs(dy) > 6 ? Math.sign(dy) : 0;
    if (sx) { if (g.lsx && sx !== g.lsx) g.rev++; g.lsx = sx; }
    if (sy) { if (g.lsy && sy !== g.lsy) g.rev++; g.lsy = sy; }
    g.x = x; g.y = y;
    const disp = Math.hypot(x - g.x0, y - g.y0);
    g.maxDisp = Math.max(g.maxDisp, disp);
    if (disp > 25) pressedId = null;
    if (g.drag) {
      if (g.drag.scroll) { if (disp > 12 && Math.abs(y - g.y0) > Math.abs(x - g.x0)) { if (!g.drag.started) { g.drag.started = true; g.drag.start(g.x0, g.y0); } g.drag.move(x, y); } }
      else g.drag.move(x, y);
    }
    if (g.onFace && st.screen === "eyes") {
      lookAt(clamp((x - C) / (W / 2.6), -1, 1), clamp((y - C) / (W / 2.6), -1, 1), 500);
      // Stroking back and forth pets it.
      if (g.petPath >= 220 && now() - g.t0 >= 350 && g.rev >= 2) { g.petPath = 0; g.rev = 0; stimulus("pet"); }
    }
  });
  function endPointer(e, cancelled) {
    if (!g.down) return;
    g.down = false;
    const [x, y] = e ? toScreen(e) : [g.x, g.y];
    const dt = now() - g.t0, dx = x - g.x0, dy = y - g.y0, disp = Math.hypot(dx, dy);
    // Moving a slider or roller, or scrolling the settings, is not a swipe.
    const dragged = !!g.drag && (!g.drag.scroll || !!g.drag.started);
    if (g.drag) { if (dragged) g.drag.end(); g.drag.started = false; }
    const id = pressedId; pressedId = null;
    if (cancelled) return;
    if (disp >= 110 && dt <= 700 && !dragged) {
      swipe(Math.abs(dx) > Math.abs(dy) ? (dx < 0 ? "left" : "right") : dy < 0 ? "up" : "down");
      return;
    }
    if (disp <= 25 && dt <= 350 && !g.long) {
      const h = hitAt(x, y);
      if (h && h.id === id) { h.tap(); return; }
      if (st.screen === "eyes") faceTap(x, y);
    }
  }
  canvas.addEventListener("pointerup", (e) => endPointer(e, false));
  canvas.addEventListener("pointercancel", () => endPointer(null, true));

  function faceTap(x, y) {
    const t = now();
    const dbl = t - g.lastTapAt <= 350 + 350 && Math.abs(x - g.lastTapX) + Math.abs(y - g.lastTapY) <= 60;
    g.lastTapAt = dbl ? 0 : t; g.lastTapX = x; g.lastTapY = y;
    if (talk.state === "listening") { sendTalk(); return; }
    if (talk.state === "speaking" || talk.state === "thinking") { stopTalk(); eyes.shown = eyes.base; showTranscript(""); return; }
    if (dbl) { startTalk(); return; }
    stimulus("tap");
  }
  // Holding still: heart eyes at 0.7 s, then a ring fills and settings open at 5 s.
  function updateHold(t) {
    if (!g.down || !g.onFace || st.screen !== "eyes") return 0;
    const still = g.maxDisp <= 30;  // a stroke that comes back is not a hold
    if (!still) return 0;
    const ms = t - g.t0;
    if (ms >= 700 && !g.long) { g.long = true; stimulus("longpress"); }
    if (ms >= 5000) { g.down = false; g.long = true; sfx("pop"); show("settings"); set.scroll = set.target = 0; return 0; }
    return ms > 700 ? (ms - 700) / 4300 : 0;
  }

  // Keyboard: arrows swipe, Enter taps, T talks, Escape goes back to the face.
  canvas.addEventListener("keydown", (e) => {
    ensureAudio();
    const map = { ArrowLeft: "left", ArrowRight: "right", ArrowUp: "up", ArrowDown: "down" };
    if (map[e.key]) { e.preventDefault(); swipe(map[e.key]); }
    else if (e.key === "Enter" || e.key === " ") { e.preventDefault(); if (st.screen === "eyes") faceTap(C, C); }
    else if (e.key === "t" || e.key === "T") { if (st.screen === "eyes") startTalk(); }
    else if (e.key === "Escape") { show("eyes"); }
  });

  // ------------------------------------------------------------------ frame
  function setSound(on) {
    st.sound = on;
    if (!on && window.speechSynthesis) window.speechSynthesis.cancel();
    if (soundBtn) { soundBtn.textContent = on ? "Sound on" : "Sound off"; soundBtn.setAttribute("aria-pressed", on ? "true" : "false"); }
  }
  if (soundBtn) soundBtn.addEventListener("click", () => { ensureAudio(); setSound(!st.sound); });
  const resetBtn = document.getElementById("sim-reset");
  if (resetBtn) resetBtn.addEventListener("click", () => {
    stopTalk(); show("eyes"); lastTouch = now(); eyes.base = eyes.shown = "neutral"; eyes.reactUntil = 0; showTranscript("");
  });

  function resize() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const px = Math.round(canvas.getBoundingClientRect().width * dpr) || W;
    if (canvas.width !== px) { canvas.width = px; canvas.height = px; }
  }
  window.addEventListener("resize", resize);
  resize();

  let last = now(), visible = true;
  document.addEventListener("visibilitychange", () => { visible = !document.hidden; if (visible) { last = now(); requestAnimationFrame(frame); } });
  function frame() {
    if (!visible) return;
    const t = now(), dt = Math.min(0.1, (t - last) / 1000);
    last = t;
    hits = []; drags = [];
    ctx.setTransform(canvas.width / W, 0, 0, canvas.height / W, 0, 0);
    ctx.fillStyle = "#000"; ctx.fillRect(0, 0, W, W);
    updateMood(t);
    updateTalk(t, dt);
    tickClocks(t);
    const holdRing = updateHold(t);
    switch (st.screen) {
      case "eyes": drawFace(dt); break;
      case "apps": drawApps(); break;
      case "themes": drawThemes(); break;
      case "clock": drawClock(); break;
      case "alarm": drawAlarm(); break;
      case "timer": drawTimer(t); break;
      case "pomodoro": drawPomodoro(t); break;
      case "countdown": if (!owner) show("eyes"); else drawCountdown(t); break;
      case "ring": drawRing(t); break;
      case "dice": drawDice(t); break;
      case "coin": drawCoin(t); break;
      case "ttt": drawTtt(); break;
      case "settings": drawSettings(); break;
      case "timezone": drawTimeZone(); break;
      case "settime": drawSetTime(); break;
    }
    if (st.screen !== "eyes") eyes.time += dt;
    if (holdRing > 0) {
      ctx.beginPath(); ctx.arc(C, C, 222, -Math.PI / 2, -Math.PI / 2 + holdRing * Math.PI * 2);
      ctx.strokeStyle = css(theme().eye); ctx.lineWidth = 10; ctx.lineCap = "round"; ctx.stroke();
    }
    if (talk.state === "listening" || talk.state === "thinking") {
      const label = talk.state === "listening" ? "Listening…" : "…";
      ctx.font = `600 22px ${FONT}`;
      const w = Math.max(80, ctx.measureText(label).width + 44);
      rr(C - w / 2, W - 112, w, 48, 24); ctx.fillStyle = "rgba(30,30,30,0.85)"; ctx.fill();
      if (talk.state === "listening") { circle(C - w / 2 + 22, W - 88, 6 + 2 * Math.sin(t / 150)); ctx.fillStyle = css(theme().eye); ctx.fill(); }
      text(label, C + (talk.state === "listening" ? 8 : 0), W - 87, 22, "#fff", 600);
    }
    if (t < toastUntil) {
      ctx.font = `600 18px ${FONT}`;
      const words = toastMsg.split(" "), lines = [""];
      for (const w of words) { const tryL = (lines[lines.length - 1] + " " + w).trim(); if (ctx.measureText(tryL).width > 280 && lines[lines.length - 1]) lines.push(w); else lines[lines.length - 1] = tryL; }
      const h = 20 + lines.length * 24;
      rr(C - 160, W - 92 - h, 320, h, 18); ctx.fillStyle = "rgba(40,40,40,0.92)"; ctx.fill();
      lines.forEach((l, i) => text(l, C, W - 92 - h + 22 + i * 24, 18, "#fff", 600));
    }
    // Brightness: the backlight.
    if (st.brightness < 100) { ctx.fillStyle = `rgba(0,0,0,${(1 - st.brightness / 100) * 0.75})`; ctx.fillRect(0, 0, W, W); }
    if (eyes.base === "asleep" && st.screen === "eyes") { ctx.fillStyle = "rgba(0,0,0,0.45)"; ctx.fillRect(0, 0, W, W); }
    requestAnimationFrame(frame);
  }
  setSound(true);
  requestAnimationFrame(frame);
})();
