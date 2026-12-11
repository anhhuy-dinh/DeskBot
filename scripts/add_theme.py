#!/usr/bin/env python3
"""Add a face to the website gallery (site/themes/).

    python3 scripts/add_theme.py [--by GITHUB_USER] '<theme code>'
    python3 scripts/add_theme.py --selftest

Checks the code with the same rules as the firmware (core/theme_code.cc) and the site
(site/theme_code.js), refuses built-in, reserved and already used names, then writes
site/themes/<slug>.json ({"code": ...}, the SD card format) and adds the face to
site/themes/index.json. The stored code is the canonical one (every key, fixed order).
Standard library only.
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
THEMES = os.path.join(ROOT, "site", "themes")
INDEX = os.path.join(THEMES, "index.json")

MAX_LEN = 200
ACCESSORIES = ["bow", "hat", "glasses", "antenna", "cat_ears", "crown", "cheeks", "freckles"]
MOUTHS = ["line", "cat", "none"]
BUILTIN_NAMES = ["aqua", "sunny", "mint", "ember", "snow", "robo", "pink"]
RESERVED_WORDS = ["add", "list", "remove", "code", "try"]


def defaults():
    return {"name": "", "eye": 0x35E6FF, "accent": 0xFF5FA2, "bg": 0x000000, "size": 100,
            "roundness": 100, "eye_w": 100, "eye_h": 100, "spacing": 98, "glint": True,
            "shading": True, "mouth": "line", "mouth_thickness": 10, "mouth_width": 100, "acc": 0}


def valid_name(name):
    return (isinstance(name, str) and 1 <= len(name) <= 16
            and re.fullmatch(r"[A-Za-z0-9 _-]+", name) is not None
            and name[0] != " " and name[-1] != " ")


def reserved_name(name):
    low = name.lower()
    if low in BUILTIN_NAMES:
        return True
    return any(low == w or low.startswith(w + " ") for w in RESERVED_WORDS)


def _int(s):
    if not re.fullmatch(r"-?[0-9]{1,6}", s) or len(s) > 6:
        return None
    return int(s)


def _clamp(v, lo, hi):
    return max(lo, min(hi, v))


def parse(code):
    """A theme dict, or None (same rules as ParseThemeCode)."""
    if not isinstance(code, str) or len(code.encode("utf-8")) > MAX_LEN:
        return None
    t = defaults()
    versioned = named = False
    for item in code.split(";"):
        if not item:
            continue
        if not versioned:
            if item != "v1":
                return None
            versioned = True
            continue
        if "=" not in item:
            continue
        k, v = item.split("=", 1)
        if k == "n":
            if not valid_name(v):
                return None
            t["name"], named = v, True
        elif k in ("e", "a", "b"):
            if not re.fullmatch(r"[0-9A-Fa-f]{6}", v):
                return None
            t[{"e": "eye", "a": "accent", "b": "bg"}[k]] = int(v, 16)
        elif k in ("g", "sh"):
            if v not in ("0", "1"):
                return None
            t["glint" if k == "g" else "shading"] = v == "1"
        elif k == "m":
            if v in MOUTHS:
                t["mouth"] = v
        elif k == "x":
            t["acc"] = 0
            for a in v.split("+"):
                if a in ACCESSORIES:
                    t["acc"] |= 1 << ACCESSORIES.index(a)
        elif k in ("s", "w", "h", "r", "mw", "sp", "mt"):
            n = _int(v)
            if n is None:
                return None
            key, lo, hi = {"s": ("size", 60, 130), "w": ("eye_w", 70, 130), "h": ("eye_h", 70, 130),
                           "r": ("roundness", 10, 150), "mw": ("mouth_width", 60, 140),
                           "sp": ("spacing", 70, 130), "mt": ("mouth_thickness", 5, 16)}[k]
            t[key] = _clamp(n, lo, hi)
    return t if versioned and named else None


def format_code(t):
    acc = "+".join(a for b, a in enumerate(ACCESSORIES) if t["acc"] & (1 << b))
    return (f"v1;n={t['name']};e={t['eye']:06X};a={t['accent']:06X};b={t['bg']:06X};s={t['size']};"
            f"w={t['eye_w']};h={t['eye_h']};r={t['roundness']};sp={t['spacing']};g={int(t['glint'])};"
            f"sh={int(t['shading'])};m={t['mouth']};mt={t['mouth_thickness']};mw={t['mouth_width']};x={acc}")


def slug(name):
    return re.sub(r"[^a-z0-9_-]+", "-", name.lower()).strip("-") or "face"


# The vectors of TestThemeCodeVectors (firmware/test/pet_host/pet_tests.cc), as in theme_code.js.
VECTORS = [
    ("v1;n=ocean;e=2EC4FF;a=FF70A6;b=000000;s=105;w=90;h=120;r=80;sp=110;g=0;sh=1;m=cat;mt=12;mw=80;x=bow+glasses",
     "v1;n=ocean;e=2EC4FF;a=FF70A6;b=000000;s=105;w=90;h=120;r=80;sp=110;g=0;sh=1;m=cat;mt=12;mw=80;x=bow+glasses"),
    ("v1;n=Plain Jane",
     "v1;n=Plain Jane;e=35E6FF;a=FF5FA2;b=000000;s=100;w=100;h=100;r=100;sp=98;g=1;sh=1;m=line;mt=10;mw=100;x="),
    ("v1;x=crown+jetpack+cat_ears;s=500;w=10;sp=999;mt=1;zz=9;m=wobbly;n=x_1-2;",
     "v1;n=x_1-2;e=35E6FF;a=FF5FA2;b=000000;s=130;w=70;h=100;r=100;sp=130;g=1;sh=1;m=line;mt=5;mw=100;x=cat_ears+crown"),
]
BAD = ["", "n=a;v1", "v2;n=a", "v1", "v1;n=", "v1;n=a=b", "v1;n=12345678901234567", "v1;n=a/b",
       "v1;n=   ", "v1;n= a", "v1;n=a ", "v1;n=a;e=12345", "v1;n=a;e=GGGGGG", "v1;n=a;e=#123456",
       "v1;n=a;s=1.5", "v1;n=a;s=", "v1;n=a;g=2", "v1;n=a;sh=yes", "v1;n=a;" + ";" * 200]


def selftest():
    fails = []
    for i, (code, want) in enumerate(VECTORS, 1):
        t = parse(code)
        if t is None:
            fails.append(f"vector {i}: rejected")
        elif format_code(t) != want:
            fails.append(f"vector {i}: {format_code(t)}")
    fails += [f"accepted bad code {b[:30]!r}" for b in BAD if parse(b) is not None]
    for n in ("Aqua", "try me", "add"):
        if not reserved_name(n):
            fails.append(f"name {n!r} not reserved")
    for n in ("tryhard", "my aqua"):
        if reserved_name(n):
            fails.append(f"name {n!r} wrongly reserved")
    return fails


def load_index():
    if not os.path.isfile(INDEX):
        return {"version": 1, "themes": []}
    with open(INDEX, encoding="utf-8") as f:
        return json.load(f)


def main(argv):
    if argv[1:] == ["--selftest"]:
        fails = selftest()
        print("\n".join(fails) if fails else "selftest ok")
        return 1 if fails else 0
    by = ""
    args = argv[1:]
    if len(args) == 3 and args[0] == "--by":
        by, args = args[1].lstrip("@"), args[2:]
        if not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})", by):
            print("error: --by takes a GitHub user name", file=sys.stderr)
            return 2
    if len(args) != 1:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    t = parse(args[0].strip())
    if t is None:
        print("error: not a valid DeskBot theme code", file=sys.stderr)
        return 1
    name = t["name"]
    if reserved_name(name):
        print(f"error: the name {name!r} is reserved (built-in theme or console word)", file=sys.stderr)
        return 1
    index = load_index()
    if any(e["name"].lower() == name.lower() for e in index["themes"]):
        print(f"error: the gallery already has a face called {name!r}", file=sys.stderr)
        return 1
    fname = slug(name) + ".json"
    if any(e["file"] == fname for e in index["themes"]) or os.path.exists(os.path.join(THEMES, fname)):
        print(f"error: site/themes/{fname} already exists", file=sys.stderr)
        return 1
    code = format_code(t)
    os.makedirs(THEMES, exist_ok=True)
    with open(os.path.join(THEMES, fname), "w", encoding="utf-8") as f:
        f.write(json.dumps({"code": code}) + "\n")
    entry = {"name": name, "file": fname, "code": code}
    if by:
        entry["by"] = by
    index["themes"].append(entry)
    with open(INDEX, "w", encoding="utf-8") as f:
        f.write(json.dumps(index, indent=2) + "\n")
    print(f"added {name!r}: site/themes/{fname}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
