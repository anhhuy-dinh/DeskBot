// DeskBot USB setup: sends Wi-Fi, the Muse token and the Gemini key to the bot's USB console.
// Own code only, no libraries. Nothing is stored (no cookies, no localStorage) and nothing
// leaves this page except over the serial port; the page's Content-Security-Policy also
// blocks every network connection (connect-src 'none').
//
// Console protocol (firmware/main/pet/pet_debug.cc), one command per line, 115200 baud:
//   wifi <ssid> <password> | wifi "<ssid>" <password>  -> WIFI saved '<ssid>', rebooting
//                                                          (or "usage: wifi ...")
//   muse token <mgst_...>   -> MUSE token ok|rejected (<fingerprint>)
//   muse pair               -> MUSE paired|not paired, ...
//   muse voice key <key>    -> MUSE voice key stored|rejected (<fingerprint>)
//   muse status             -> MUSE token: ... / MUSE <pairing> / MUSE chat: ... / MUSE link: ...
//   muse voice status       -> MUSE voice: ... / MUSE voice timing: ... / MUSE voice key: ...
'use strict';

(() => {
  const ESPRESSIF_VID = 0x303a;
  const MASK = '•••';
  const LINE_MAX = 250; // the bot reads console lines of up to 255 bytes
  const SECRET_PATTERNS = [/mgst_[A-Za-z0-9_-]+/g, /AIza[A-Za-z0-9_.-]+/g];

  const $ = (id) => document.getElementById(id);
  const utf8 = new TextEncoder();

  let port = null;
  let reader = null;
  let readLoopDone = null;
  let closing = false;
  let busy = false;
  let reconnectUntil = 0; // after a Wi-Fi save the bot reboots; reopen it if it comes back
  let pending = '';
  const waiters = [];
  // Values sent in this visit, kept in memory only to hide them if they ever come back.
  const secrets = new Set();

  // ---------------------------------------------------------------- output

  function redact(text) {
    let out = text;
    for (const s of secrets) {
      if (s.length >= 4) out = out.split(s).join(MASK);
    }
    for (const re of SECRET_PATTERNS) out = out.replace(re, MASK);
    return out;
  }

  function show(id, text, kind) {
    const el = $(id);
    el.textContent = text;
    el.className = 'result' + (kind ? ' ' + kind : '');
  }

  function log(line) {
    const pre = $('log');
    pre.textContent += line + '\n';
    if (pre.textContent.length > 20000) pre.textContent = pre.textContent.slice(-15000);
    pre.scrollTop = pre.scrollHeight;
  }

  // ---------------------------------------------------------------- serial

  function onLine(raw) {
    const line = redact(raw.replace(/\x1b\[[0-9;]*m/g, '').replace(/\r/g, '').trimEnd());
    if (/^(MUSE|WIFI)/.test(line)) log(line);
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
    while ((nl = pending.indexOf('\n')) >= 0) {
      onLine(pending.slice(0, nl));
      pending = pending.slice(nl + 1);
    }
    if (pending.length > 4096) pending = ''; // a runaway line (a screenshot): drop it
  }

  // Collects the lines matching `accept` until one matches `done` (ok) or `ms` pass.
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
    const p = port;
    const decoder = new TextDecoder();
    while (port === p && p.readable && !closing) {
      reader = p.readable.getReader();
      try {
        for (;;) {
          const { value, done } = await reader.read();
          if (done) break;
          onText(decoder.decode(value, { stream: true }));
        }
      } catch (e) {
        // Lost device (port.readable becomes null) or a recoverable glitch (loop again).
      } finally {
        reader.releaseLock();
        reader = null;
      }
    }
    if (!closing && port === p) dropped();
  }

  async function send(cmd) {
    if (!port || !port.writable) throw new Error('not connected');
    const writer = port.writable.getWriter();
    try {
      await writer.write(utf8.encode(cmd + '\n'));
    } finally {
      writer.releaseLock();
    }
  }

  // Sends a command and waits for its reply lines.
  async function ask(cmd, accept, done, ms) {
    const reply = expect(accept, done, ms);
    await send(cmd);
    return reply;
  }

  async function openPort(p) {
    await p.open({ baudRate: 115200 });
    // RTS on resets the board: keep DTR on and RTS off, as scripts/pet_cli.py does.
    await p.setSignals({ dataTerminalReady: true, requestToSend: false });
    port = p;
    closing = false;
    pending = '';
    readLoopDone = readLoop();
    setConnected(true);
  }

  async function connect(anyDevice) {
    if (busy) return;
    busy = true;
    show('conn-result', '', '');
    try {
      const options = anyDevice ? {} : { filters: [{ usbVendorId: ESPRESSIF_VID }] };
      const p = await navigator.serial.requestPort(options);
      await openPort(p);
      show('conn-result', 'Connected. Fill in the steps below.', 'ok');
    } catch (e) {
      if (e && e.name === 'NotFoundError') {
        show('conn-result', 'No device chosen. Click Connect and pick DeskBot from the list.', 'bad');
      } else if (e && e.name === 'InvalidStateError') {
        show('conn-result', 'That device is already open, maybe in another tab. Close it there and try again.', 'bad');
      } else {
        show('conn-result', 'Could not open DeskBot. Close other programs or tabs using it (such as the install page), then try again.', 'bad');
      }
    } finally {
      busy = false;
      refresh();
    }
  }

  async function disconnect() {
    closing = true;
    reconnectUntil = 0;
    try { if (reader) await reader.cancel(); } catch (e) { /* already gone */ }
    if (readLoopDone) await readLoopDone.catch(() => {});
    try { if (port) await port.close(); } catch (e) { /* already closed */ }
    cleanup();
  }

  // The port went away (unplugged, or rebooting after a Wi-Fi save).
  function dropped() {
    const p = port;
    try { if (p) p.close().catch(() => {}); } catch (e) { /* ignore */ }
    cleanup();
    if (Date.now() < reconnectUntil) {
      show('conn-result', 'DeskBot is restarting. It reconnects by itself in a moment; if not, click Connect again.', 'wait');
    } else {
      show('conn-result', 'DeskBot was disconnected. Plug it in and click Connect again.', 'bad');
    }
  }

  function cleanup() {
    port = null;
    reader = null;
    readLoopDone = null;
    for (const w of waiters.slice()) finish(w, false);
    setConnected(false);
  }

  function setConnected(on) {
    $('conn-dot').classList.toggle('on', on);
    $('conn-text').textContent = on ? 'Connected' : 'Not connected';
    $('connect').classList.toggle('hidden', on);
    $('disconnect').classList.toggle('hidden', !on);
    refresh();
  }

  function refresh() {
    const ready = !!port && !busy;
    for (const id of ['wifi', 'muse', 'voice', 'check']) $(id).disabled = !ready;
    $('connect').disabled = busy;
    $('connect-any').disabled = busy || !!port;
  }

  async function run(job) {
    if (busy || !port) return;
    busy = true;
    refresh();
    try {
      await job();
    } finally {
      busy = false;
      refresh();
    }
  }

  // ---------------------------------------------------------------- Wi-Fi

  const byteLength = (s) => utf8.encode(s).length;
  const hasControl = (s) => /[\u0000-\u001f\u007f]/.test(s);

  // `wifi "<ssid>" <password>`: the bot unescapes \" and \\ in the quoted name and takes the
  // rest of the line as the password (spaces allowed). The plain form works on older firmware.
  function wifiCommand(ssid, pass) {
    if (pass && !/\s/.test(pass) && !/\s/.test(ssid) && !ssid.startsWith('"')) {
      return 'wifi ' + ssid + ' ' + pass;
    }
    const quoted = '"' + ssid.replace(/\\/g, '\\\\').replace(/"/g, '\\"') + '"';
    return 'wifi ' + quoted + (pass ? ' ' + pass : '');
  }

  async function saveWifi() {
    const ssid = $('ssid').value.trim();
    const pass = $('wifi-pass').value;
    if (!ssid) return show('wifi-result', 'Type the Wi-Fi name.', 'bad');
    if (byteLength(ssid) > 32) return show('wifi-result', 'That Wi-Fi name is too long (32 characters at most).', 'bad');
    if (byteLength(pass) > 64) return show('wifi-result', 'That password is too long (64 characters at most).', 'bad');
    if (hasControl(ssid) || hasControl(pass)) return show('wifi-result', 'The name or password contains a character DeskBot can\'t take.', 'bad');
    const cmd = wifiCommand(ssid, pass);
    if (byteLength(cmd) > LINE_MAX) return show('wifi-result', 'The name and password are too long together.', 'bad');
    if (pass) secrets.add(pass);
    show('wifi-result', 'Sending...', 'wait');
    await run(async () => {
      reconnectUntil = Date.now() + 30000;
      const r = await ask(cmd, /^(WIFI |usage: wifi)/, /^(WIFI saved|usage: wifi)/, 4000);
      const line = r.lines[r.lines.length - 1] || '';
      if (line.startsWith('WIFI saved')) {
        $('wifi-pass').value = '';
        show('wifi-result', 'Saved. DeskBot restarts now and joins "' + ssid + '". Give it about 20 seconds, then use Check below (click Connect again first if it disconnected).', 'ok');
      } else {
        reconnectUntil = 0;
        show('wifi-result', line ? 'DeskBot didn\'t accept that. Check the name and password.' : noAnswer(), 'bad');
      }
    });
  }

  // ---------------------------------------------------------------- Muse token

  async function saveToken() {
    const token = $('token').value.replace(/\s+/g, '');
    if (!token) return show('muse-result', 'Paste your Muse token.', 'bad');
    if (!/^mgst_[A-Za-z0-9_-]+$/.test(token) || token.length < 20 || token.length > 128) {
      return show('muse-result', 'That doesn\'t look like a Muse SDK token. It starts with mgst_. Copy it again from gadgets.muse.ai.', 'bad');
    }
    secrets.add(token);
    show('muse-result', 'Sending...', 'wait');
    await run(async () => {
      const r = await ask('muse token ' + token, /^(MUSE token (ok|rejected)|unknown command: muse)/,
                          /^(MUSE token (ok|rejected)|unknown command: muse)/, 4000);
      const line = r.lines[0] || '';
      if (/^MUSE token ok/.test(line)) {
        $('token').value = '';
        // The bot only advertises to the app at boot or on request: ask now.
        const p = await ask('muse pair', /^MUSE (not )?paired/, /^MUSE (not )?paired/, 4000);
        const paired = /^MUSE paired/.test(p.lines[0] || '');
        show('muse-result', paired
          ? 'Token saved. DeskBot is already paired with Muse.'
          : 'Token saved. DeskBot is now waiting for the Muse app: go to step 4 and pair.', 'ok');
      } else if (/^MUSE token rejected/.test(line)) {
        show('muse-result', 'DeskBot rejected the token. Copy it again from gadgets.muse.ai (it starts with mgst_).', 'bad');
      } else if (line.startsWith('unknown command')) {
        show('muse-result', 'This DeskBot doesn\'t have Muse yet. Install the latest DeskBot first (step 1).', 'bad');
      } else {
        show('muse-result', noAnswer(), 'bad');
      }
    });
  }

  // ---------------------------------------------------------------- Gemini key

  async function saveKey() {
    const key = $('gkey').value.replace(/\s+/g, '');
    if (!key) return show('voice-result', 'Paste your Gemini key.', 'bad');
    if (!/^[A-Za-z0-9_.-]{20,128}$/.test(key)) {
      return show('voice-result', 'That doesn\'t look like a Gemini API key. Copy it again from AI Studio.', 'bad');
    }
    secrets.add(key);
    show('voice-result', 'Sending...', 'wait');
    await run(async () => {
      const r = await ask('muse voice key ' + key, /^(MUSE voice key (stored|rejected)|unknown command: muse)/,
                          /^(MUSE voice key (stored|rejected)|unknown command: muse)/, 4000);
      const line = r.lines[0] || '';
      if (/^MUSE voice key stored/.test(line)) {
        $('gkey').value = '';
        show('voice-result', 'Key saved. Muse\'s next replies are spoken.', 'ok');
      } else if (/^MUSE voice key rejected/.test(line)) {
        show('voice-result', 'DeskBot rejected the key. Copy it again from AI Studio.', 'bad');
      } else if (line.startsWith('unknown command')) {
        show('voice-result', 'This DeskBot doesn\'t have Muse yet. Install the latest DeskBot first (step 1).', 'bad');
      } else {
        show('voice-result', noAnswer(), 'bad');
      }
    });
  }

  // ---------------------------------------------------------------- Check

  const find = (lines, re) => lines.find((l) => re.test(l)) || '';

  function summarize(st, vo) {
    const items = [];
    const add = (kind, text) => items.push({ kind, text });

    const token = find(st, /^MUSE token: /).replace('MUSE token: ', '');
    if (!token) add('bad', 'No answer about Muse.');
    else if (token === 'none') add('bad', 'No Muse token yet: do step 3.');
    else add('ok', 'Muse token saved.');

    const pairing = find(st, /^MUSE (not )?paired/);
    if (/^MUSE paired/.test(pairing)) add('ok', 'Paired with Muse.');
    else if (pairing) add('bad', token && token !== 'none' ? 'Not paired yet: do step 4 in the Muse app.' : 'Not paired yet (save the token first).');

    const chat = find(st, /^MUSE chat: /).replace('MUSE chat: ', '');
    if (/^Connected/.test(chat)) add('ok', 'Wi-Fi works and DeskBot is connected to Muse. Double-tap the eyes to talk.');
    else if (/^Offline/.test(chat)) add('bad', 'DeskBot isn\'t on Wi-Fi. Check the Wi-Fi name and password (step 2), and that the network is 2.4 GHz.');
    else if (/^(Connecting|Saved)/.test(chat)) add('wait', 'Connecting to Muse... Check again in a few seconds.');
    else if (/^Can't connect/.test(chat)) add('bad', 'DeskBot is online but can\'t reach Muse right now. Try again in a minute.');
    else if (/^Not set up/.test(chat)) add('bad', 'Muse isn\'t set up: pair in the Muse app (step 4).');
    if (/muse needs approval/.test(chat)) add('wait', 'Muse is waiting for your approval in the Muse app.');
    if (/muse out of credits/.test(chat)) add('bad', 'Your Muse account is out of credits.');

    const voice = find(vo, /^MUSE voice: /).replace('MUSE voice: ', '').replace(/^not started, /, '');
    if (!voice) {
      add('bad', 'No answer about the voice.');
    } else if (/^off/.test(voice)) {
      add('wait', 'Spoken replies are switched off, so replies show as text.');
    } else if (/key none/.test(voice)) {
      add('wait', 'No Gemini key: replies show as text. Do step 5 for a voice.');
    } else if (/rejected/.test(voice)) {
      add('bad', 'Google rejected the Gemini key. Make a new key and save it again (step 5).');
    } else {
      add('ok', 'Voice on: Muse\'s replies are spoken.');
      const cool = /cooldown ([^;]+);/.exec(voice);
      if (cool && cool[1].trim() !== 'none') add('wait', 'The free voice limit is used up for now; replies show as text until it resets.');
    }
    return items;
  }

  async function check() {
    show('check-result', 'Asking DeskBot...', 'wait');
    $('check-summary').textContent = '';
    await run(async () => {
      const st = await ask('muse status', /^(MUSE |unknown command: muse)/, /^(MUSE link: |unknown command: muse)/, 4000);
      if (st.lines.some((l) => l.startsWith('unknown command'))) {
        show('check-result', 'This DeskBot doesn\'t have Muse yet. Install the latest DeskBot first (step 1).', 'bad');
        return;
      }
      const vo = await ask('muse voice status', /^MUSE voice/, /^MUSE voice key: /, 4000);
      if (!st.lines.length && !vo.lines.length) {
        show('check-result', noAnswer(), 'bad');
        return;
      }
      show('check-result', 'Here is what DeskBot says:', 'ok');
      const ul = $('check-summary');
      for (const item of summarize(st.lines, vo.lines)) {
        const li = document.createElement('li');
        const mark = item.kind === 'ok' ? 'OK: ' : item.kind === 'wait' ? 'Note: ' : 'Fix: ';
        const b = document.createElement('strong');
        b.textContent = mark;
        li.append(b, document.createTextNode(item.text));
        ul.append(li);
      }
    });
  }

  function noAnswer() {
    return 'DeskBot didn\'t answer. Make sure the latest DeskBot is installed (step 1), then unplug it, plug it back in and click Connect again.';
  }

  // ---------------------------------------------------------------- page

  function forgetTyped() {
    for (const id of ['wifi-pass', 'token', 'gkey']) $(id).value = '';
    secrets.clear();
  }

  function init() {
    if (!('serial' in navigator)) {
      $('unsupported').classList.remove('hidden');
      $('connect').disabled = true;
      $('connect-any').disabled = true;
      return;
    }
    $('connect').addEventListener('click', () => connect(false));
    $('connect-any').addEventListener('click', () => connect(true));
    $('disconnect').addEventListener('click', () => {
      disconnect().then(() => show('conn-result', 'Disconnected.', ''));
    });
    $('wifi-form').addEventListener('submit', (e) => { e.preventDefault(); saveWifi(); });
    $('muse-form').addEventListener('submit', (e) => { e.preventDefault(); saveToken(); });
    $('voice-form').addEventListener('submit', (e) => { e.preventDefault(); saveKey(); });
    $('check-btn').addEventListener('click', check);

    for (const btn of document.querySelectorAll('button[data-show]')) {
      btn.addEventListener('click', () => {
        const input = $(btn.dataset.show);
        const showing = input.type === 'text';
        input.type = showing ? 'password' : 'text';
        btn.textContent = showing ? 'Show' : 'Hide';
        btn.setAttribute('aria-pressed', String(!showing));
      });
    }

    // After a Wi-Fi save the bot reboots: if its USB port comes back, reopen it.
    navigator.serial.addEventListener('connect', (e) => {
      if (port || busy || Date.now() > reconnectUntil) return;
      openPort(e.target)
        .then(() => show('conn-result', 'DeskBot restarted and is connected again.', 'ok'))
        .catch(() => show('conn-result', 'DeskBot restarted. Click Connect to continue.', 'wait'));
    });
    navigator.serial.addEventListener('disconnect', (e) => {
      if (port && e.target === port) dropped();
    });

    window.addEventListener('pagehide', () => {
      forgetTyped();
      if (port) disconnect();
    });
    forgetTyped();
    refresh();
  }

  init();
})();
