#!/usr/bin/env bash
# Put the current DeskBot firmware into the install site (site/firmware/) for ESP Web Tools.
#   scripts/site_firmware.sh             build (as release.sh does), copy the parts, write the manifest
#   scripts/site_firmware.sh --no-build  use the existing firmware/build as is
#   scripts/site_firmware.sh --check     only run the safety check on site/
# The safety check fails if anything under site/ contains a value from .env, an SDK token
# (mgst_..., placeholders of x only are fine) or a Google API key (AIza...), is a .env file, or is a copy of a backups/*.bin
# image. It never prints a secret, only which file and which .env name matched.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SITE="$ROOT/site"
OUT="$SITE/firmware"
BUILD="$ROOT/firmware/build"

safety_check() {
  python3 -I - "$ROOT" "$SITE" <<'PY'
import hashlib, os, re, sys
root, site = sys.argv[1], sys.argv[2]

# .env values (read here only, never printed). Short values are skipped: too common to mean anything.
secrets = {}
env = os.path.join(root, ".env")
if os.path.isfile(env):
    for line in open(env, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        name, value = line.split("=", 1)
        name = name.strip().removeprefix("export ").strip()
        value = value.strip().strip("'\"")
        if len(value) >= 8:
            secrets[name] = value.encode()

backups = set()
bdir = os.path.join(root, "backups")
if os.path.isdir(bdir):
    for f in os.listdir(bdir):
        if f.endswith(".bin"):
            h = hashlib.sha256()
            with open(os.path.join(bdir, f), "rb") as fh:
                for chunk in iter(lambda: fh.read(1 << 20), b""):
                    h.update(chunk)
            backups.add(h.hexdigest())

token_re = re.compile(rb"mgst_[A-Za-z0-9_\-]{8,}")
gkey_re = re.compile(rb"AIza[0-9A-Za-z_\-]{30,}")
problems = []
count = 0
for dirpath, _, files in os.walk(site):
    for f in files:
        path = os.path.join(dirpath, f)
        rel = os.path.relpath(path, root)
        count += 1
        if f.startswith(".env"):
            problems.append(f"{rel}: is a .env file")
            continue
        data = open(path, "rb").read()
        if hashlib.sha256(data).hexdigest() in backups:
            problems.append(f"{rel}: is a copy of a backups/ image")
        for name, value in secrets.items():
            if value in data:
                problems.append(f"{rel}: contains the value of {name} from .env")
        # Placeholders such as mgst_xxxxxxxx are fine.
        if any(set(m.group()[5:].lower()) != {ord("x")} for m in token_re.finditer(data)):
            problems.append(f"{rel}: contains something that looks like a Muse SDK token (mgst_...)")
        if gkey_re.search(data):
            problems.append(f"{rel}: contains something that looks like a Google API key (AIza...)")
        if len(data) > 8 * 1024 * 1024:
            problems.append(f"{rel}: is larger than 8 MB (a full flash image?)")

if problems:
    print("SAFETY CHECK FAILED:")
    for p in problems:
        print("  - " + p)
    sys.exit(1)
print(f"Safety check passed: {count} files under site/, {len(secrets)} .env values, "
      f"{len(backups)} backup images checked; no secrets, tokens, keys or backup copies.")
PY
}

case "${1:-}" in
  --check) safety_check; exit 0 ;;
  --no-build) ;;
  "")
    . "$ROOT/scripts/env.sh"
    (cd "$ROOT/firmware" && python scripts/build.py deskbot/deskbot-amoled-1.75 --wake-word disabled) ;;
  *) echo "usage: $0 [--no-build | --check]" >&2; exit 2 ;;
esac

[ -f "$BUILD/flash_args" ] || { echo "no firmware/build/flash_args: build the firmware first" >&2; exit 1; }

# The parts, their offsets (from flash_args) and stable names in the site.
declare -a NAMES=(bootloader.bin partition-table.bin ota_data_initial.bin deskbot.bin assets.bin)
declare -a FILES=(bootloader/bootloader.bin partition_table/partition-table.bin ota_data_initial.bin xiaozhi.bin generated_assets.bin)
declare -a OFFSETS=()
for f in "${FILES[@]}"; do
  off=$(awk -v f="$f" '$2 == f { print $1 }' "$BUILD/flash_args")
  [ -n "$off" ] || { echo "$f is not in firmware/build/flash_args" >&2; exit 1; }
  [ -f "$BUILD/$f" ] || { echo "missing firmware/build/$f" >&2; exit 1; }
  OFFSETS+=("$off")
done

VERSION="$(tr -d ' \n' < "$ROOT/VERSION")"
HASH="$(git -C "$ROOT" rev-parse --short HEAD)"
git -C "$ROOT" diff --quiet HEAD -- firmware 2>/dev/null || HASH="$HASH-dirty"
FULL="$VERSION-$HASH"

rm -rf "$OUT"
mkdir -p "$OUT"
for i in "${!FILES[@]}"; do
  cp "$BUILD/${FILES[$i]}" "$OUT/${NAMES[$i]}"
done

python3 -I - "$OUT" "$FULL" "${NAMES[@]}" -- "${OFFSETS[@]}" <<'PY'
import json, os, sys
out, version = sys.argv[1], sys.argv[2]
rest = sys.argv[3:]
sep = rest.index("--")
names, offsets = rest[:sep], rest[sep + 1:]
manifest = {
    "name": "DeskBot",
    "version": version,
    "new_install_prompt_erase": True,
    "new_install_improv_wait_time": 0,
    "builds": [{
        "chipFamily": "ESP32-S3",
        "parts": [{"path": n, "offset": int(o, 16)} for n, o in zip(names, offsets)],
    }],
}
with open(os.path.join(out, "manifest.json"), "w") as f:
    json.dump(manifest, f, indent=2)
    f.write("\n")
PY

echo "Firmware $FULL -> site/firmware/"
total=0
for i in "${!NAMES[@]}"; do
  size=$(wc -c < "$OUT/${NAMES[$i]}" | tr -d ' ')
  total=$((total + size))
  printf "  %-8s %-22s %9d bytes\n" "${OFFSETS[$i]}" "${NAMES[$i]}" "$size"
done
printf "  total %33d bytes (%.1f MB)\n" "$total" "$(echo "$total / 1048576" | bc -l)"

# Nothing unsafe stays in the site: the copied firmware goes if the check fails.
safety_check || { rm -rf "$OUT"; echo "removed site/firmware/" >&2; exit 1; }
