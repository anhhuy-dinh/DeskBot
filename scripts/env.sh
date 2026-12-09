# Source me: . scripts/env.sh   — sets up ESP-IDF v6.1 for DeskBot builds
export IDF_TOOLS_PATH=/Volumes/huy/esp/.espressif
export PATH=/opt/homebrew/opt/python@3.12/libexec/bin:$PATH
. /Volumes/huy/esp/esp-idf/export.sh > /dev/null
export DESKBOT_PORT=${DESKBOT_PORT:-/dev/cu.usbmodem21101}
