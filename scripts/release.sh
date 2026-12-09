#!/usr/bin/env bash
# Build the DeskBot firmware and produce one merged image (flash at offset 0x0).
#   scripts/release.sh            build + write releases/deskbot-<version>.bin
#   scripts/release.sh flash      ...and flash it to $DESKBOT_PORT
#   scripts/release.sh restore    flash the original backup (backups/deskimon-full-16MB.bin)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/env.sh"
cd "$ROOT/firmware"

if [[ "${1:-}" == "restore" ]]; then
  esptool.py --chip esp32s3 -p "$DESKBOT_PORT" -b 921600 write_flash 0x0 "$ROOT/backups/deskimon-full-16MB.bin"
  exit 0
fi

python scripts/build.py deskbot/deskbot-amoled-1.75 --wake-word disabled
BASE=$(python -c "import json;print(json.load(open('build/project_description.json'))['project_version'])")
VERSION="$(cat "$ROOT/VERSION")-xz$BASE"  # DeskBot version + xiaozhi base version
mkdir -p "$ROOT/releases"
OUT="$ROOT/releases/deskbot-$VERSION.bin"
(cd build && esptool.py --chip esp32s3 merge_bin -o "$OUT" --flash_mode dio --flash_size 16MB @flash_args)
echo "Release image: $OUT"

if [[ "${1:-}" == "flash" ]]; then
  esptool.py --chip esp32s3 -p "$DESKBOT_PORT" -b 921600 write_flash 0x0 "$OUT"
fi
