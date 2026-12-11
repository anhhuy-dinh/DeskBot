// "Make a face": the DeskBot face editor. The face lives in the page's address
// (#t=<theme code>), so the address is the share link. Sends to the bot over USB with the
// console commands of firmware/main/pet/pet_debug.cc:
//   theme add <code>    -> THEME ok <name> | THEME error bad-code|full|reserved-name
//   theme try <code>    -> THEME ok | THEME error bad-code
//   theme list          -> THEME item <builtin|custom|sd> <code> ... THEME end
//   theme remove <name> -> THEME removed <name> | THEME error not-found
// Own code, no dependencies, nothing stored; nothing leaves the page except over the cable.
(function () {
  "use strict";
  const DT = window.DeskTheme, DF = window.DeskFace;
  const $ = (id) => document.getElementById(id);
  const canvas = $("face-preview");
  if (!canvas || !canvas.getContext || !DT || !DF) return;
  const ctx = canvas.getContext("2d");
  const reduced = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const now = () => performance.now();

  const DEFAULT_NAME = "my face";
  // A prefilled issue (.github/ISSUE_TEMPLATE/theme.yml); a person reviews it before it
  // reaches the gallery (scripts/add_theme.py).
  const SUBMIT = "https://github.com/anhhuy-dinh/DeskBot/issues/new?template=theme.yml";
  let th = Object.assign(DT.defaults(), { name: DEFAULT_NAME });

  // ------------------------------------------------------------------ the theme <-> the form
  const hex = (v) => "#" + DT.hex6(v).toLowerCase();
  const pct = (v) => Math.round(v * 100) + "%";

  function syncForm() {
    $("preview-name").textContent = th.name;
    if (document.activeElement !== $("f-name")) $("f-name").value = th.name;
    for (const el of document.querySelectorAll("input[type=color][data-key]")) el.value = hex(th[el.dataset.key]);
    for (const el of document.querySelectorAll("input[type=range][data-key]")) {
      const k = el.dataset.key, div = Number(el.dataset.div);
      el.value = String(Math.round(th[k] * div));
      const out = document.querySelector(`output[data-for="${k}"]`);
      if (out) out.textContent = div === 100 ? pct(th[k]) : String(th[k]);
    }
    for (const el of document.querySelectorAll("input[type=checkbox][data-key]")) el.checked = !!th[el.dataset.key];
    for (const el of document.querySelectorAll("input[name=mouth]")) el.checked = el.value === th.mouth;
    for (const el of document.querySelectorAll("#acc-chips button")) {
      el.setAttribute("aria-pressed", String(!!(th.acc & (1 << Number(el.dataset.bit)))));
    }
    for (const id of ["mouth_thickness", "mouth_width"]) {
      const el = document.querySelector(`input[data-key="${id}"]`);
      el.disabled = th.mouth === "none";
    }
  }

  // The form changed: the address, the code box and the links follow.
  function changed() {
    const part = DT.toUrlPart(th);
    try { history.replaceState(null, "", "#" + part); } catch (e) { /* file:// */ }
    if (document.activeElement !== $("f-code")) $("f-code").value = DT.format(th);
    $("try-link").href = "try.html?" + part;
    $("submit-link").href = SUBMIT + "&title=" + encodeURIComponent("Face: " + th.name) +
      "&face_name=" + encodeURIComponent(th.name) + "&code=" + encodeURIComponent(DT.format(th));
    syncForm();
  }

  function setTheme(t) {
    th = Object.assign(DT.defaults(), t);
    changed();
  }

  function bindForm() {
    for (const el of document.querySelectorAll("input[type=color][data-key]")) {
      el.addEventListener("input", () => { th[el.dataset.key] = parseInt(el.value.slice(1), 16); changed(); });
    }
    for (const el of document.querySelectorAll("input[type=range][data-key]")) {
      el.addEventListener("input", () => {
        const div = Number(el.dataset.div);
        th[el.dataset.key] = div === 1 ? Number(el.value) : Number(el.value) / div;
        changed();
      });
    }
    for (const el of document.querySelectorAll("input[type=checkbox][data-key]")) {
      el.addEventListener("change", () => { th[el.dataset.key] = el.checked; changed(); });
    }
    for (const el of document.querySelectorAll("input[name=mouth]")) {
      el.addEventListener("change", () => { if (el.checked) { th.mouth = el.value; changed(); } });
    }
    const chips = $("acc-chips");
    DT.ACCESSORIES.forEach((_, bit) => {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "chip";
      b.dataset.bit = String(bit);
      b.textContent = DT.ACC_LABELS[bit];
      b.setAttribute("aria-pressed", "false");
      b.addEventListener("click", () => { th.acc ^= 1 << bit; changed(); });
      chips.appendChild(b);
    });
    const name = $("f-name");
    name.addEventListener("input", () => {
      const v = name.value;
      const ok = DT.validName(v);
      name.setAttribute("aria-invalid", String(!ok));
      $("name-hint").classList.toggle("bad-text", !ok);
      if (ok) { th.name = v; changed(); }
    });
    const settle = () => { name.value = th.name; name.removeAttribute("aria-invalid"); $("name-hint").classList.remove("bad-text"); };
    name.addEventListener("blur", settle);
    name.addEventListener("change", settle);

    const start = $("f-start");
    for (const b of DT.BUILTINS) {
      const o = document.createElement("option");
      o.value = b.name;
      o.textContent = b.name;
      start.appendChild(o);
    }
    start.addEventListener("change", () => {
      const b = DT.BUILTINS.find((x) => x.name === start.value);
      if (b) setTheme(Object.assign({}, b, { name: th.name }));
      start.value = "";
    });
  }

  // ------------------------------------------------------------------ share
  function result(id, text, kind) {
    const el = $(id);
    el.textContent = text;
    el.className = "result" + (kind ? " " + kind : "");
  }
  function shareUrl() {
    const base = location.href.split("#")[0];
    return base + "#" + DT.toUrlPart(th);
  }
  async function copyLink() {
    const url = shareUrl();
    try {
      await navigator.clipboard.writeText(url);
      result("share-result", "Link copied. Anyone who opens it sees this face.", "ok");
    } catch (e) {
      $("f-code").value = url;
      $("f-code").select();
      result("share-result", "Copy the link from the box above.", "wait");
    }
  }
  function download() {
    const body = JSON.stringify({ code: DT.format(th) }) + "\n";
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([body], { type: "application/json" }));
    a.download = th.name.replace(/ /g, "-") + ".json";
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 5000);
    result("share-result", `Saved ${a.download}. Put it in a folder called "themes" on a microSD card (FAT32).`, "ok");
  }
  function loadCode() {
    let v = $("f-code").value.trim();
    const hashAt = v.indexOf("#t=") >= 0 ? v.indexOf("#t=") : v.indexOf("?t=");
    const t = hashAt >= 0 ? DT.fromUrlPart(v.slice(hashAt)) : DT.parse(v);
    if (!t) { result("share-result", "That isn't a DeskBot face code (it starts with v1;).", "bad"); return; }
    setTheme(t);
    result("share-result", `Loaded "${t.name}".`, "ok");
  }

  // ------------------------------------------------------------------ the preview
  const eyes = DF.createEyes(now());
  const CYCLE = ["neutral", "happy", "neutral", "love", "neutral", "surprised", "neutral", "angry"];
  let cycleAt = now() + 3000, cycleI = 0, pinnedUntil = 0;

  function resize() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const px = Math.round(canvas.getBoundingClientRect().width * dpr) || DF.W;
    if (canvas.width !== px) { canvas.width = px; canvas.height = px; }
  }
  let last = now(), visible = true;
  function frame() {
    if (!visible) return;
    const t = now(), dt = Math.min(0.1, (t - last) / 1000);
    last = t;
    if (t >= cycleAt && t >= pinnedUntil) {
      cycleI = (cycleI + 1) % CYCLE.length;
      eyes.base = eyes.shown = CYCLE[cycleI];
      cycleAt = t + (CYCLE[cycleI] === "neutral" ? 3500 : 2200);
      syncMood();
    }
    ctx.setTransform(canvas.width / DF.W, 0, 0, canvas.height / DF.W, 0, 0);
    DF.draw(ctx, th, eyes, dt, t, { reduced });
    requestAnimationFrame(frame);
  }
  function syncMood() {
    for (const b of document.querySelectorAll("[data-expr]")) {
      b.setAttribute("aria-pressed", String(b.dataset.expr === eyes.base));
    }
  }
  function bindPreview() {
    syncMood();
    for (const b of document.querySelectorAll("[data-expr]")) {
      b.addEventListener("click", () => {
        eyes.base = eyes.shown = b.dataset.expr;
        eyes.reactUntil = 0;
        pinnedUntil = now() + 6000;
        cycleAt = pinnedUntil;
        syncMood();
      });
    }
    canvas.addEventListener("pointermove", (e) => {
      const r = canvas.getBoundingClientRect();
      const x = ((e.clientX - r.left) / r.width) * 2 - 1, y = ((e.clientY - r.top) / r.height) * 2 - 1;
      DF.lookAt(eyes, x * 1.2, y * 1.2, 800, now());
    });
    window.addEventListener("resize", resize);
    document.addEventListener("visibilitychange", () => {
      visible = !document.hidden;
      if (visible) { last = now(); requestAnimationFrame(frame); }
    });
    resize();
    requestAnimationFrame(frame);
  }

  // ------------------------------------------------------------------ DeskBot over USB
  let busy = false;
  const bot = window.DeskSerial && window.DeskSerial.supported()
    ? window.DeskSerial.create({ onState: setConnected, onDropped: () => result("bot-result", "DeskBot was unplugged. Plug it in and press Connect.", "bad") })
    : null;

  function refresh() {
    const ready = !!bot && bot.isOpen() && !busy;
    $("send").disabled = !ready;
    $("preview-bot").disabled = !ready;
    $("connect").disabled = busy || !bot;
    for (const b of document.querySelectorAll("#bot-faces button, #gallery-list button[data-bot]")) b.disabled = !ready;
  }
  function setConnected(on) {
    $("conn-dot").classList.toggle("on", on);
    $("conn-text").textContent = on ? "Connected" : "Not connected";
    $("connect").classList.toggle("hidden", on);
    $("disconnect").classList.toggle("hidden", !on);
    if (!on) renderFaces(null);
    refresh();
  }
  async function run(job) {
    if (busy || !bot || !bot.isOpen()) return;
    busy = true;
    refresh();
    try { await job(); } finally { busy = false; refresh(); }
  }
  const NO_ANSWER = "DeskBot didn't answer. Update its firmware on the Flash page, then try again.";

  async function connect() {
    if (busy || !bot) return;
    busy = true;
    refresh();
    try {
      await bot.connect(false);
      result("bot-result", "Connected.", "ok");
    } catch (e) {
      if (e && e.name === "NotFoundError") result("bot-result", "No device chosen. Press Connect and pick DeskBot (USB JTAG/serial debug unit).", "bad");
      else if (e && e.name === "InvalidStateError") result("bot-result", "DeskBot is open somewhere else (another tab?). Close it there and try again.", "bad");
      else result("bot-result", "Couldn't open DeskBot. Close other programs or tabs using it, then try again.", "bad");
    } finally {
      busy = false;
      refresh();
    }
    if (bot.isOpen()) await run(listFaces);
  }

  async function sendFace(face) {
    const t = face || th;
    const code = DT.format(t);
    const r = await bot.ask("theme add " + code, /^THEME (ok|error)/, /^THEME (ok|error)/, 5000);
    const line = r.lines[r.lines.length - 1] || "";
    if (!r.ok) result("bot-result", NO_ANSWER, "bad");
    else if (line.startsWith("THEME ok")) result("bot-result", `Saved "${t.name}" on DeskBot. It's wearing it now; it's also in the theme gallery (swipe right).`, "ok");
    else if (/full/.test(line)) result("bot-result", "DeskBot already has 8 faces. Remove one below, then save again.", "bad");
    else if (/reserved-name/.test(line)) result("bot-result", "That name belongs to a built-in theme. Pick another name.", "bad");
    else result("bot-result", "DeskBot couldn't read this face. Update its firmware on the Flash page.", "bad");
    await listFaces();
  }

  async function previewOnBot() {
    const r = await bot.ask("theme try " + DT.format(th), /^THEME (ok|error)/, /^THEME (ok|error)/, 5000);
    const line = r.lines[r.lines.length - 1] || "";
    if (!r.ok) result("bot-result", NO_ANSWER, "bad");
    else if (line.startsWith("THEME ok")) result("bot-result", "DeskBot shows it until the next theme change. Nothing is saved.", "ok");
    else result("bot-result", "DeskBot couldn't read this face. Update its firmware on the Flash page.", "bad");
  }

  async function listFaces() {
    const r = await bot.ask("theme list", /^THEME (item|end)/, /^THEME end/, 5000);
    if (!r.ok) { renderFaces(null, NO_ANSWER); return; }
    const faces = [];
    for (const line of r.lines) {
      const m = /^THEME item custom (.+)$/.exec(line);
      const t = m && DT.parse(m[1]);
      if (t) faces.push(t);
    }
    renderFaces(faces);
  }

  async function removeFace(name) {
    const r = await bot.ask("theme remove " + name, /^THEME (removed|error)/, /^THEME (removed|error)/, 5000);
    if (!r.ok) result("bot-result", NO_ANSWER, "bad");
    else if ((r.lines[0] || "").startsWith("THEME removed")) result("bot-result", `Removed "${name}".`, "ok");
    else result("bot-result", `DeskBot has no face called "${name}".`, "bad");
    await listFaces();
  }

  function renderFaces(faces, note) {
    const ul = $("bot-faces");
    ul.textContent = "";
    if (!faces) {
      const li = document.createElement("li");
      li.className = "muted";
      li.textContent = note || "Connect to see the faces saved on it (up to 8).";
      ul.appendChild(li);
      return;
    }
    if (!faces.length) {
      const li = document.createElement("li");
      li.className = "muted";
      li.textContent = "No faces of your own yet.";
      ul.appendChild(li);
    }
    for (const t of faces) {
      const li = document.createElement("li");
      const icon = document.createElement("canvas");
      icon.width = icon.height = 112;
      icon.className = "make-icon";
      icon.setAttribute("aria-hidden", "true");
      const ictx = icon.getContext("2d");
      DF.drawIcon(ictx, t, 56, 56, 108, false);
      const name = document.createElement("span");
      name.textContent = t.name;
      const edit = document.createElement("button");
      edit.type = "button";
      edit.className = "secondary toggle";
      edit.textContent = "Edit";
      edit.addEventListener("click", () => { setTheme(t); result("bot-result", `Editing "${t.name}". Save on DeskBot to update it.`, "ok"); });
      const rm = document.createElement("button");
      rm.type = "button";
      rm.className = "secondary toggle";
      rm.textContent = "Remove";
      rm.setAttribute("aria-label", `Remove ${t.name} from DeskBot`);
      rm.addEventListener("click", () => run(() => removeFace(t.name)));
      li.append(icon, name, edit, rm);
      ul.appendChild(li);
    }
    refresh();
  }

  function bindBot() {
    if (!bot) {
      $("unsupported").classList.remove("hidden");
      $("connect").disabled = true;
      return;
    }
    $("connect").addEventListener("click", connect);
    $("disconnect").addEventListener("click", () => bot.disconnect().then(() => result("bot-result", "Disconnected.", "")));
    $("send").addEventListener("click", () => run(() => sendFace(th)));
    $("preview-bot").addEventListener("click", () => run(previewOnBot));
    window.addEventListener("pagehide", () => { if (bot.isOpen()) bot.disconnect(); });
    refresh();
  }

  // ------------------------------------------------------------------ the gallery
  // site/themes/index.json, written by scripts/add_theme.py. Every code is parsed again
  // here and drawn with DeskFace; names and credits only ever go in as text.
  const cards = [];
  let galleryLast = now();

  function galleryFrame() {
    const t = now(), dt = Math.min(0.1, (t - galleryLast) / 1000);
    galleryLast = t;
    let any = false;
    for (const c of cards) {
      if (!c.shown) continue;
      any = true;
      if (t >= c.cycleAt) {
        c.i = (c.i + 1) % CYCLE.length;
        c.eyes.base = c.eyes.shown = CYCLE[c.i];
        c.cycleAt = t + (CYCLE[c.i] === "neutral" ? 3000 + Math.random() * 2000 : 2200);
      }
      c.ctx.setTransform(c.canvas.width / DF.W, 0, 0, c.canvas.height / DF.W, 0, 0);
      DF.draw(c.ctx, c.t, c.eyes, dt, t, { reduced });
    }
    if (any && !reduced && !document.hidden) requestAnimationFrame(galleryFrame);
    else galleryRunning = false;
  }
  let galleryRunning = false;
  function wakeGallery() {
    if (galleryRunning || reduced || document.hidden) return;
    galleryRunning = true;
    galleryLast = now();
    requestAnimationFrame(galleryFrame);
  }

  function galleryCard(t, by) {
    const li = document.createElement("li");
    li.className = "card";
    const canvas = document.createElement("canvas");
    canvas.width = canvas.height = 360;
    canvas.setAttribute("role", "img");
    canvas.setAttribute("aria-label", `The ${t.name} face`);
    const h = document.createElement("h3");
    h.textContent = t.name;
    li.append(canvas, h);
    if (by) {
      const p = document.createElement("p");
      p.className = "by muted";
      p.textContent = "by @" + by;
      li.appendChild(p);
    }
    const actions = document.createElement("div");
    actions.className = "actions";
    const edit = document.createElement("button");
    edit.type = "button";
    edit.className = "secondary";
    edit.textContent = "Edit";
    edit.setAttribute("aria-label", `Edit ${t.name}`);
    edit.addEventListener("click", () => {
      setTheme(t);
      result("share-result", `Loaded "${t.name}". Change anything you like.`, "ok");
      $("main").scrollIntoView({ behavior: reduced ? "auto" : "smooth" });
    });
    const save = document.createElement("button");
    save.type = "button";
    save.textContent = "Save";
    save.dataset.bot = "1";
    save.disabled = true;
    save.title = "Connect DeskBot first (Send to DeskBot, above)";
    save.setAttribute("aria-label", `Save ${t.name} on DeskBot`);
    save.addEventListener("click", () => run(() => sendFace(t)));
    actions.append(edit, save);
    li.appendChild(actions);
    const c = { t, canvas, ctx: canvas.getContext("2d"), eyes: DF.createEyes(now()), i: 0,
      cycleAt: now() + 1500 + Math.random() * 3000, shown: false };
    cards.push(c);
    c.ctx.setTransform(canvas.width / DF.W, 0, 0, canvas.height / DF.W, 0, 0);
    DF.draw(c.ctx, t, c.eyes, 0, now(), { reduced: true });  // a still frame until it scrolls into view
    return { li, c };
  }

  async function loadGallery() {
    const ul = $("gallery-list"), note = $("gallery-note");
    let index;
    try {
      const r = await fetch("themes/index.json", { cache: "no-cache" });
      if (!r.ok) throw new Error(String(r.status));
      index = await r.json();
    } catch (e) {
      note.textContent = "The gallery couldn't load. Reload the page to try again.";
      return;
    }
    const seen = new Set();
    const io = "IntersectionObserver" in window ? new IntersectionObserver((entries) => {
      for (const e of entries) {
        const c = cards.find((x) => x.canvas === e.target);
        if (c) c.shown = e.isIntersecting;
      }
      wakeGallery();
    }) : null;
    for (const e of (index && Array.isArray(index.themes) ? index.themes : [])) {
      const t = e && typeof e.code === "string" ? DT.parse(e.code) : null;
      if (!t || seen.has(t.name.toLowerCase())) continue;
      seen.add(t.name.toLowerCase());
      const by = typeof e.by === "string" && /^[A-Za-z0-9][A-Za-z0-9-]{0,38}$/.test(e.by) ? e.by : "";
      const { li, c } = galleryCard(t, by);
      ul.appendChild(li);
      if (io) io.observe(c.canvas);
    }
    if (!cards.length) note.textContent = "No faces here yet. Be the first!";
    document.addEventListener("visibilitychange", wakeGallery);
    refresh();
  }

  // ------------------------------------------------------------------ start
  function fromAddress() {
    const t = DT.fromUrlPart(location.hash) || DT.fromUrlPart(location.search);
    if (t) setTheme(t);
    return !!t;
  }
  bindForm();
  if (!fromAddress()) changed();
  window.addEventListener("hashchange", () => {
    const t = DT.fromUrlPart(location.hash);
    if (t && DT.format(t) !== DT.format(th)) setTheme(t);
  });
  $("editor").addEventListener("submit", (e) => e.preventDefault());
  $("copy-link").addEventListener("click", copyLink);
  $("download").addEventListener("click", download);
  $("load-code").addEventListener("click", loadCode);
  $("f-code").addEventListener("keydown", (e) => { if (e.key === "Enter") { e.preventDefault(); loadCode(); } });
  $("reset").addEventListener("click", () => { setTheme({ name: DEFAULT_NAME }); result("share-result", "", ""); });
  bindPreview();
  bindBot();
  loadGallery();
  if (/[?&]selftest\b/.test(location.search)) {
    const fails = DT.selfTest();
    result("share-result", fails.length ? "Self-test failed: " + fails.join("; ") : "Self-test: all theme code vectors OK.", fails.length ? "bad" : "ok");
  }
})();
