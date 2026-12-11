// DeskBot's live face on the home page: the eyes follow the cursor (or a finger), and the
// face changes expression: happy over buttons and links, surprised while you press,
// a giggle when you click it, sleepy after a while without movement. Blinks on its own.
// Own code, no dependencies. Does nothing with prefers-reduced-motion (the face stays still).
(function () {
  "use strict";
  const svg = document.getElementById("live-face");
  if (!svg || !window.requestAnimationFrame) return;
  if (window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches) return;

  const $ = (id) => document.getElementById(id);
  const eyeL = $("lf-eye-l"), eyeR = $("lf-eye-r"), eyes = $("lf-eyes");
  const mouth = $("lf-mouth"), oMouth = $("lf-o"), cheeks = $("lf-cheeks");
  const glints = svg.querySelectorAll(".lf-glint");
  const CL = [149.5, 227], CR = [349.5, 227];  // eye centres (viewBox units)

  // Expressions: eye scale (sx, sy), eye lift, mouth (half width, y, curve), "o" mouth, cheeks.
  const MOODS = {
    neutral:   { sx: 1,    sy: 1,    lift: 0,   w: 36, y: 346, c: 12, o: 0,  ch: 0 },
    happy:     { sx: 1.06, sy: 0.34, lift: 26,  w: 58, y: 336, c: 46, o: 0,  ch: 1 },
    laugh:     { sx: 1.08, sy: 0.22, lift: 30,  w: 66, y: 332, c: 62, o: 0,  ch: 1 },
    surprised: { sx: 0.9,  sy: 1.14, lift: -8,  w: 0,  y: 352, c: 0,  o: 1,  ch: 0 },
    sleepy:    { sx: 1.04, sy: 0.14, lift: 46,  w: 22, y: 350, c: 2,  o: 0,  ch: 0 },
  };
  const cur = Object.assign({ lx: 0, ly: 0, gx: 0, gy: 0, bounce: 0 }, MOODS.neutral);
  const tgt = Object.assign({ lx: 0, ly: 0 }, MOODS.neutral);

  let base = "neutral";          // mood from where the pointer is (hover)
  let override = null, overrideUntil = 0;  // short-lived moods (surprise, giggle)
  let pressing = false;
  let lastMove = performance.now();
  let blinkAt = performance.now() + 2500, blinkUntil = 0, doubleBlink = false;
  let visible = true;

  const now = () => performance.now();
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const flash = (mood, ms) => { override = mood; overrideUntil = now() + ms; };

  function setLook(x, y) {
    const r = svg.getBoundingClientRect();
    const cx = r.left + r.width / 2, cy = r.top + r.height * 0.48;
    const span = Math.max(window.innerWidth, window.innerHeight) * 0.45;
    tgt.lx = clamp((x - cx) / span, -1, 1);
    tgt.ly = clamp((y - cy) / span, -1, 1);
  }

  function wake() {
    const wasSleepy = mood() === "sleepy";
    lastMove = now();
    if (wasSleepy) flash("surprised", 650);
  }

  function mood() {
    const t = now();
    if (override && t < overrideUntil) return override;
    override = null;
    if (pressing) return "surprised";
    if (t - lastMove > 15000) return "sleepy";
    return base;
  }

  window.addEventListener("pointermove", (e) => { wake(); setLook(e.clientX, e.clientY); }, { passive: true });
  window.addEventListener("pointerdown", (e) => { wake(); setLook(e.clientX, e.clientY); pressing = true; }, { passive: true });
  window.addEventListener("pointerup", () => { pressing = false; }, { passive: true });
  window.addEventListener("pointercancel", () => { pressing = false; }, { passive: true });
  document.addEventListener("pointerleave", () => { tgt.lx = 0; tgt.ly = 0; });
  document.addEventListener("pointerover", (e) => {
    base = e.target.closest && e.target.closest("a, button, summary") ? "happy" : "neutral";
  });
  svg.addEventListener("click", () => { pressing = false; flash("laugh", 1300); cur.bounce = 1; });
  window.addEventListener("keydown", wake);
  window.addEventListener("scroll", wake, { passive: true });
  if ("IntersectionObserver" in window) {
    new IntersectionObserver((es) => { visible = es[0].isIntersecting; if (visible) requestAnimationFrame(frame); })
      .observe(svg);
  }

  function eyeTransform(c, dx, dy, sx, sy) {
    return `translate(${dx.toFixed(2)} ${dy.toFixed(2)}) translate(${c[0]} ${c[1]}) ` +
           `scale(${sx.toFixed(3)} ${sy.toFixed(3)}) translate(${-c[0]} ${-c[1]})`;
  }

  let last = now();
  function frame() {
    if (!visible) return;
    const t = now();
    const dt = Math.min(0.05, (t - last) / 1000);
    last = t;

    // Blink every 2.5-6 s, sometimes twice; not while squinting or asleep.
    const m = mood();
    Object.assign(tgt, MOODS[m]);
    if (m === "sleepy") { tgt.lx *= 0.3; tgt.ly = 0.35; }
    let blink = 1;
    if (t >= blinkAt && m !== "sleepy" && m !== "happy" && m !== "laugh") {
      blinkUntil = t + 120;
      blinkAt = doubleBlink ? t + 260 : t + 2500 + Math.random() * 3500;
      doubleBlink = !doubleBlink && Math.random() < 0.25;
    }
    if (t < blinkUntil) blink = 0.08;

    // Ease towards the target (faster for the gaze than for the expression).
    const k = 1 - Math.exp(-dt * 14), ke = 1 - Math.exp(-dt * 10);
    cur.lx += (tgt.lx - cur.lx) * k;
    cur.ly += (tgt.ly - cur.ly) * k;
    for (const key of ["sx", "sy", "lift", "w", "y", "c", "o", "ch"]) cur[key] += (tgt[key] - cur[key]) * ke;
    cur.bounce = Math.max(0, cur.bounce - dt * 0.8);
    const hop = m === "laugh" ? Math.abs(Math.sin(t / 90)) * 10 * cur.bounce : 0;

    const dx = cur.lx * 28, dy = cur.ly * 20 + cur.lift * 0.5 - hop;
    const sy = cur.sy * blink;
    eyeL.setAttribute("transform", eyeTransform(CL, dx, dy, cur.sx, sy));
    eyeR.setAttribute("transform", eyeTransform(CR, dx, dy, cur.sx, sy));
    // The glints shift a little more than the eyes (they sit "in front"): reads as depth.
    for (const g of glints) g.setAttribute("transform", `translate(${(cur.lx * 10).toFixed(2)} ${(cur.ly * 8).toFixed(2)})`);
    eyes.setAttribute("opacity", "1");

    const mx = 244 + cur.lx * 14, my = cur.y + cur.ly * 8 - hop * 0.6;
    const w = Math.max(0, cur.w);
    mouth.setAttribute("d", `M${(mx - w).toFixed(1)} ${my.toFixed(1)} Q${mx.toFixed(1)} ${(my + cur.c).toFixed(1)} ${(mx + w).toFixed(1)} ${my.toFixed(1)}`);
    mouth.setAttribute("opacity", w < 2 ? "0" : "1");
    oMouth.setAttribute("cx", mx.toFixed(1));
    oMouth.setAttribute("cy", (my + 6).toFixed(1));
    oMouth.setAttribute("rx", (16 * cur.o).toFixed(1));
    oMouth.setAttribute("ry", (22 * cur.o).toFixed(1));
    cheeks.setAttribute("opacity", cur.ch.toFixed(2));

    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
})();
