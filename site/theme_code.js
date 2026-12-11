// DeskBot theme codes in the browser: a mirror of firmware/main/pet/core/theme_code.cc
// and themes.cc. Keep the two in step; selfTest() runs the same vectors as the C++ host
// test (TestThemeCodeVectors). Own code, no dependencies.
(function () {
  "use strict";

  const MAX_LEN = 200;
  const ACCESSORIES = ["bow", "hat", "glasses", "antenna", "cat_ears", "crown", "cheeks", "freckles"];
  const ACC_LABELS = ["Bow", "Party hat", "Glasses", "Antenna", "Cat ears", "Crown", "Cheeks", "Freckles"];
  const MOUTHS = ["line", "cat", "none"];

  // EyeTheme defaults (themes.h): today's look.
  function defaults() {
    return {
      name: "", eye: 0x35e6ff, accent: 0xff5fa2, bg: 0x000000,
      size: 1, roundness: 1, eye_w: 1, eye_h: 1, spacing: 98,
      glint: true, shading: true, mouth: "line", mouth_thickness: 10, mouth_width: 1,
      acc: 0,  // accessory bits, in ACCESSORIES order
    };
  }

  function builtin(name, eye, accent, size, roundness, acc) {
    return Object.assign(defaults(), { name, eye, accent, size, roundness, acc: acc || 0 });
  }
  // core/themes.cc
  const BUILTINS = [
    builtin("aqua", 0x35e6ff, 0xff5fa2, 1.0, 1.0),
    builtin("sunny", 0xffc93c, 0xff6b6b, 1.0, 1.0),
    builtin("mint", 0x5cffb0, 0xff7ac8, 0.95, 1.0),
    builtin("ember", 0xff6b3d, 0xffd23f, 1.05, 0.6),
    builtin("snow", 0xf2f4ff, 0xff8fb8, 1.0, 1.0),
    builtin("robo", 0x7cff4f, 0xff4f7c, 1.1, 0.3),
    builtin("pink", 0xff9acd, 0xff3d8b, 1.0, 1.0, 1),
  ];

  function validName(name) {
    return typeof name === "string" && name.length >= 1 && name.length <= 16 &&
      /^[A-Za-z0-9 _-]+$/.test(name) && name[0] !== " " && name[name.length - 1] !== " ";
  }

  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  function parseIntStrict(s) {
    if (!/^-?[0-9]{1,6}$/.test(s) || s.length > 6) return null;
    return parseInt(s, 10);
  }
  const byteLength = (s) => new TextEncoder().encode(s).length;

  // Returns a theme, or null for a code that is too long, has another version, no valid
  // name, a bad colour or a malformed number (as ParseThemeCode).
  function parse(code) {
    if (typeof code !== "string" || byteLength(code) > MAX_LEN) return null;
    const t = defaults();
    let versioned = false, named = false;
    for (const item of code.split(";")) {
      if (!item) continue;
      if (!versioned) {
        if (item !== "v1") return null;
        versioned = true;
        continue;
      }
      const eq = item.indexOf("=");
      if (eq < 0) continue;
      const k = item.slice(0, eq), v = item.slice(eq + 1);
      if (k === "n") {
        if (!validName(v)) return null;
        t.name = v;
        named = true;
      } else if (k === "e" || k === "a" || k === "b") {
        if (!/^[0-9A-Fa-f]{6}$/.test(v)) return null;
        t[k === "e" ? "eye" : k === "a" ? "accent" : "bg"] = parseInt(v, 16);
      } else if (k === "g" || k === "sh") {
        if (v !== "0" && v !== "1") return null;
        t[k === "g" ? "glint" : "shading"] = v === "1";
      } else if (k === "m") {
        if (MOUTHS.includes(v)) t.mouth = v;
      } else if (k === "x") {
        t.acc = 0;
        for (const a of v.split("+")) {
          const b = ACCESSORIES.indexOf(a);
          if (b >= 0) t.acc |= 1 << b;
        }
      } else if (["s", "w", "h", "r", "mw", "sp", "mt"].includes(k)) {
        const n = parseIntStrict(v);
        if (n === null) return null;
        if (k === "s") t.size = clamp(n, 60, 130) / 100;
        else if (k === "w") t.eye_w = clamp(n, 70, 130) / 100;
        else if (k === "h") t.eye_h = clamp(n, 70, 130) / 100;
        else if (k === "r") t.roundness = clamp(n, 10, 150) / 100;
        else if (k === "mw") t.mouth_width = clamp(n, 60, 140) / 100;
        else if (k === "sp") t.spacing = clamp(n, 70, 130);
        else t.mouth_thickness = clamp(n, 5, 16);
      }
    }
    return versioned && named ? t : null;
  }

  const hex6 = (v) => (v & 0xffffff).toString(16).toUpperCase().padStart(6, "0");
  const pct = (f) => Math.round(f * 100);

  // The canonical code: every key, in a fixed order (as FormatThemeCode).
  function format(t) {
    const acc = ACCESSORIES.filter((_, b) => t.acc & (1 << b)).join("+");
    return `v1;n=${t.name};e=${hex6(t.eye)};a=${hex6(t.accent)};b=${hex6(t.bg)};s=${pct(t.size)};` +
      `w=${pct(t.eye_w)};h=${pct(t.eye_h)};r=${pct(t.roundness)};sp=${t.spacing};g=${t.glint ? 1 : 0};` +
      `sh=${t.shading ? 1 : 0};m=${t.mouth};mt=${t.mouth_thickness};mw=${pct(t.mouth_width)};x=${acc}`;
  }

  // Eye centre to face centre in px (EyeSpacingPx): the eyes neither overlap nor run off.
  function spacingPx(t, screenW) {
    const halfW = (118 * t.size * t.eye_w) / 2;
    const most = screenW / 2 - 20 - halfW, least = halfW + 6 * t.size;
    return Math.max(Math.min(t.spacing * t.size, most), Math.min(least, most));
  }

  // A theme code from a URL part ("?t=..." or "#t=..."), without turning '+' into a space
  // (as URLSearchParams would: '+' joins accessories). Null when absent or unreadable.
  function fromUrlPart(part) {
    for (const kv of (part || "").replace(/^[?#]/, "").split("&")) {
      if (kv.slice(0, 2) !== "t=") continue;
      try { return parse(decodeURIComponent(kv.slice(2))); } catch (e) { return null; }
    }
    return null;
  }
  // Codes only hold A-Z a-z 0-9 ; = _ - space and '+': only the last two need escaping,
  // which keeps share links readable.
  const toUrlPart = (t) => "t=" + format(t).replace(/%/g, "%25").replace(/ /g, "%20").replace(/\+/g, "%2B");

  // The vectors of TestThemeCodeVectors (firmware/test/pet_host/pet_tests.cc).
  const VECTORS = [
    ["v1;n=ocean;e=2EC4FF;a=FF70A6;b=000000;s=105;w=90;h=120;r=80;sp=110;g=0;sh=1;m=cat;mt=12;mw=80;x=bow+glasses",
      "v1;n=ocean;e=2EC4FF;a=FF70A6;b=000000;s=105;w=90;h=120;r=80;sp=110;g=0;sh=1;m=cat;mt=12;mw=80;x=bow+glasses"],
    ["v1;n=Plain Jane",
      "v1;n=Plain Jane;e=35E6FF;a=FF5FA2;b=000000;s=100;w=100;h=100;r=100;sp=98;g=1;sh=1;m=line;mt=10;mw=100;x="],
    ["v1;x=crown+jetpack+cat_ears;s=500;w=10;sp=999;mt=1;zz=9;m=wobbly;n=x_1-2;",
      "v1;n=x_1-2;e=35E6FF;a=FF5FA2;b=000000;s=130;w=70;h=100;r=100;sp=130;g=1;sh=1;m=line;mt=5;mw=100;x=cat_ears+crown"],
  ];
  const BAD = ["", "n=a;v1", "v2;n=a", "v1", "v1;n=", "v1;n=a=b", "v1;n=12345678901234567", "v1;n=a/b",
    "v1;n=   ", "v1;n= a", "v1;n=a ", "v1;n=a;e=12345", "v1;n=a;e=GGGGGG", "v1;n=a;e=#123456", "v1;n=a;s=1.5",
    "v1;n=a;s=", "v1;n=a;g=2", "v1;n=a;sh=yes"];

  // Returns a list of failures (empty when everything matches the firmware).
  function selfTest() {
    const fails = [];
    VECTORS.forEach(([code, want], i) => {
      const t = parse(code);
      if (!t) fails.push(`vector ${i + 1}: rejected`);
      else if (format(t) !== want) fails.push(`vector ${i + 1}: ${format(t)}`);
    });
    for (const bad of BAD) if (parse(bad)) fails.push(`accepted bad code "${bad}"`);
    if (parse("v1;n=a;" + ";".repeat(200))) fails.push("accepted a code over 200 bytes");
    for (const b of BUILTINS) {
      const t = parse(format(b));
      if (!t || format(t) !== format(b)) fails.push(`built-in ${b.name} does not round-trip`);
    }
    const big = Object.assign(defaults(), { name: "Sixteen chars ok", mouth: "none", acc: 255 });
    if (format(big).length > MAX_LEN) fails.push("longest code over the limit");
    const plus = fromUrlPart("?" + toUrlPart(Object.assign(defaults(), { name: "u r l", acc: 5 })));
    if (!plus || plus.acc !== 5 || plus.name !== "u r l") fails.push("URL round-trip");
    if (!fromUrlPart("?a=1&t=v1;n=x;x=bow+hat") || fromUrlPart("?t=v1;n=x;x=bow+hat").acc !== 3) fails.push("raw '+' in a URL");
    const d = Object.assign(defaults(), { name: "d" });
    if (Math.abs(spacingPx(d, 466) - 98) > 0.01) fails.push("default spacing");
    return fails;
  }

  window.DeskTheme = { MAX_LEN, ACCESSORIES, ACC_LABELS, MOUTHS, BUILTINS, defaults, validName, parse, format,
    spacingPx, selfTest, hex6, fromUrlPart, toUrlPart };
})();
