#!/usr/bin/env bash
# Send the Gemini API key from .env (GEMINI_API_KEY=...) to the bot over USB, for Muse's
# spoken replies. The key is stored in the bot's NVS and never printed here or by the bot.
#   scripts/gemini_key.sh          store the key, then print `muse voice status`
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/env.sh" > /dev/null 2>&1 || { echo "could not set up ESP-IDF (scripts/env.sh)" >&2; exit 1; }
[ -n "${DESKBOT_PORT:-}" ] || { echo "no board found: plug in the bot over USB (or set DESKBOT_PORT)" >&2; exit 1; }
[ -f "$ROOT/.env" ] || { echo "no .env with GEMINI_API_KEY" >&2; exit 1; }
# Read only GEMINI_API_KEY; nothing else from .env reaches the child process.
GEMINI_API_KEY=$(sed -n 's/^GEMINI_API_KEY=//p' "$ROOT/.env" | tail -1 | tr -d '"'"'"'\r ')
[ -n "$GEMINI_API_KEY" ] || { echo "GEMINI_API_KEY is not set in .env" >&2; exit 1; }
GEMINI_API_KEY="$GEMINI_API_KEY" python - "$DESKBOT_PORT" <<'PY'
import os, re, sys, time, serial
key = os.environ["GEMINI_API_KEY"]
s = serial.Serial()
s.port, s.baudrate, s.timeout = sys.argv[1], 115200, 0.2
s.dtr, s.rts = True, False  # RTS on would reset the board
s.open()
def read(sec):
    end, buf = time.time() + sec, b""
    while time.time() < end:
        buf += s.read(4096)
    return buf.decode("utf-8", "replace")
read(0.5)
s.write(("muse voice key " + key + "\n").encode()); s.flush()
out = read(1.5)
s.write(b"muse voice status\n"); s.flush()
out += read(1.5)
out = re.sub(r"AIza[A-Za-z0-9_\-]+", "AIza<redacted>", out.replace(key, "<key>"))
print("\n".join(l for l in out.splitlines() if l.startswith("MUSE")) or out[-800:])
PY
