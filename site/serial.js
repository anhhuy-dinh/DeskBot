// DeskBot's USB console from the browser (Web Serial), for the face editor: open the
// bot's port, send one-line commands, collect the reply lines. Same rules as setup.js and
// scripts/pet_cli.py: 115200 baud, DTR on and RTS off (RTS on resets the board).
// Own code, no dependencies; nothing leaves the page except over the cable.
(function () {
  "use strict";
  const ESPRESSIF_VID = 0x303a;
  const utf8 = new TextEncoder();

  // hooks: onState(connected), onDropped() (unplugged).
  function create(hooks) {
    hooks = hooks || {};
    let port = null, reader = null, readLoopDone = null, closing = false, pending = "";
    const waiters = [];

    function onLine(raw) {
      const line = raw.replace(/\x1b\[[0-9;]*m/g, "").replace(/\r/g, "").trimEnd();
      for (const w of waiters.slice()) {
        if (w.accept.test(line)) {
          w.lines.push(line);
          if (w.done.test(line)) finish(w, true);
        }
      }
    }
    function onText(text) {
      pending += text;
      let nl;
      while ((nl = pending.indexOf("\n")) >= 0) {
        onLine(pending.slice(0, nl));
        pending = pending.slice(nl + 1);
      }
      if (pending.length > 4096) pending = "";  // a runaway line (a screenshot): drop it
    }
    function expect(accept, done, ms) {
      return new Promise((resolve) => {
        const w = { accept, done, lines: [], resolve };
        w.timer = setTimeout(() => finish(w, false), ms);
        waiters.push(w);
      });
    }
    function finish(w, ok) {
      clearTimeout(w.timer);
      const i = waiters.indexOf(w);
      if (i >= 0) waiters.splice(i, 1);
      w.resolve({ ok, lines: w.lines });
    }
    async function readLoop() {
      const p = port, decoder = new TextDecoder();
      while (port === p && p.readable && !closing) {
        reader = p.readable.getReader();
        try {
          for (;;) {
            const { value, done } = await reader.read();
            if (done) break;
            onText(decoder.decode(value, { stream: true }));
          }
        } catch (e) {
          // Lost device (readable becomes null) or a recoverable glitch (loop again).
        } finally {
          reader.releaseLock();
          reader = null;
        }
      }
      if (!closing && port === p) dropped();
    }
    async function send(cmd) {
      if (!port || !port.writable) throw new Error("not connected");
      const writer = port.writable.getWriter();
      try { await writer.write(utf8.encode(cmd + "\n")); } finally { writer.releaseLock(); }
    }
    // Sends a command and waits for the reply lines matching `accept`, up to one matching
    // `done`, or ms. Resolves to { ok, lines }.
    async function ask(cmd, accept, done, ms) {
      const reply = expect(accept, done, ms);
      await send(cmd);
      return reply;
    }
    async function openPort(p) {
      await p.open({ baudRate: 115200 });
      await p.setSignals({ dataTerminalReady: true, requestToSend: false });
      port = p;
      closing = false;
      pending = "";
      readLoopDone = readLoop();
      if (hooks.onState) hooks.onState(true);
    }
    // Asks the user to pick the bot (Espressif USB, or any device). Throws the Web Serial
    // errors (NotFoundError: nothing chosen; InvalidStateError: open elsewhere).
    async function connect(anyDevice) {
      const p = await navigator.serial.requestPort(anyDevice ? {} : { filters: [{ usbVendorId: ESPRESSIF_VID }] });
      await openPort(p);
    }
    function cleanup() {
      port = null; reader = null; readLoopDone = null;
      for (const w of waiters.slice()) finish(w, false);
      if (hooks.onState) hooks.onState(false);
    }
    async function disconnect() {
      closing = true;
      try { if (reader) await reader.cancel(); } catch (e) { /* already gone */ }
      if (readLoopDone) await readLoopDone.catch(() => {});
      try { if (port) await port.close(); } catch (e) { /* already closed */ }
      cleanup();
    }
    function dropped() {
      try { if (port) port.close().catch(() => {}); } catch (e) { /* ignore */ }
      cleanup();
      if (hooks.onDropped) hooks.onDropped();
    }
    if ("serial" in navigator) {
      navigator.serial.addEventListener("disconnect", (e) => { if (port && e.target === port) dropped(); });
    }
    return { connect, disconnect, ask, send, isOpen: () => !!port };
  }

  window.DeskSerial = { supported: () => "serial" in navigator, create };
})();
