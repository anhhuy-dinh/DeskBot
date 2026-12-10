#!/usr/bin/env bash
# Send the Muse SDK token from .env (MUSE_SDK_TOKEN=mgst_...) to the bot over USB.
# The token is stored in the bot's NVS and never printed here or by the bot.
#   scripts/muse_token.sh          store the token, then print `muse status`
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/env.sh" > /dev/null 2>&1 || { echo "could not set up ESP-IDF (scripts/env.sh)" >&2; exit 1; }
[ -n "${DESKBOT_PORT:-}" ] || { echo "no board found: plug in the bot over USB (or set DESKBOT_PORT)" >&2; exit 1; }
[ -f "$ROOT/.env" ] || { echo "no .env with MUSE_SDK_TOKEN" >&2; exit 1; }
# Read only MUSE_SDK_TOKEN; nothing else from .env reaches the child process.
MUSE_SDK_TOKEN=$(sed -n 's/^MUSE_SDK_TOKEN=//p' "$ROOT/.env" | tail -1 | tr -d '"'"'"'\r ')
[ -n "$MUSE_SDK_TOKEN" ] || { echo "MUSE_SDK_TOKEN is not set in .env" >&2; exit 1; }
MUSE_SDK_TOKEN="$MUSE_SDK_TOKEN" python - "$DESKBOT_PORT" <<'EOF'
import os, re, sys, time, serial
tok = os.environ["MUSE_SDK_TOKEN"]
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
s.write(("muse token " + tok + "\n").encode()); s.flush()
out = read(1.5)
s.write(b"muse status\n"); s.flush()
out += read(1.5)
out = re.sub(r"mgst_[A-Za-z0-9_\-]+", "mgst_<redacted>", out.replace(tok, "<token>"))
print("\n".join(l for l in out.splitlines() if l.startswith("MUSE")) or out[-800:])
EOF
