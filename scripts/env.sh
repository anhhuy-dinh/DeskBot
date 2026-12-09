# Source me: . scripts/env.sh   — sets up ESP-IDF v6.1 for DeskBot builds.
# Uses an already-exported ESP-IDF if idf.py is on PATH; otherwise DESKBOT_IDF_PATH
# (default: the maintainer's /Volumes/huy/esp layout).
if ! command -v idf.py > /dev/null 2>&1; then
  export IDF_TOOLS_PATH=${IDF_TOOLS_PATH:-/Volumes/huy/esp/.espressif}
  [ -d /opt/homebrew/opt/python@3.12/libexec/bin ] && export PATH=/opt/homebrew/opt/python@3.12/libexec/bin:$PATH
  . "${DESKBOT_IDF_PATH:-/Volumes/huy/esp/esp-idf}/export.sh" > /dev/null
fi
# Serial port of the board: first USB modem unless DESKBOT_PORT is set.
if [ -z "${DESKBOT_PORT:-}" ]; then
  DESKBOT_PORT=$(find /dev -maxdepth 1 \( -name 'cu.usbmodem*' -o -name 'ttyACM*' \) 2>/dev/null | sort | head -1)
  export DESKBOT_PORT
fi
