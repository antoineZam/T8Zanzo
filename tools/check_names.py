#!/usr/bin/env python3
"""Looks in the TEKKEN 8 exe on disk for the Unreal names Zanzo needs (the list in src/needs.cpp).

Nothing runs: the exe is only read. The engine's generated registration code keeps a reflected class's name as
UTF-16 text and a function's or a property's name as UTF-8 text; both encodings are looked for. A name found only
inside a longer one (no zero byte before and after it) is reported as such: it is probably not there.
The running game has the last word: Zanzo.log lists the same names, found by reflection (UNREAL lines).

Usage: python tools/check_names.py [path to Polaris-Win64-Shipping.exe]
Standard library only (Python 3.8 or later). Exit code: 0 every required name (or its alternative) found,
1 a required one missing, 2 the exe or the list cannot be read.
"""
from __future__ import annotations

import mmap
import re
import struct
import sys
from pathlib import Path

DEFAULT_EXE = (r"C:\Program Files (x86)\Steam\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64"
               r"\Polaris-Win64-Shipping.exe")
SRC = Path(__file__).resolve().parent.parent / "src"
NEEDS = SRC / "needs.cpp"
GAME = SRC / "game.cpp"  # kBuilds: the builds Zanzo was made on

ENTRY = re.compile(
    r'\{\s*"(/Script/[^"]+)"\s*,\s*"(J\d)"\s*,\s*(true|false)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*(nullptr|"[^"]*")\s*\}',
    re.S)


BUILD = re.compile(r'\{\s*(0x[0-9a-fA-F]+)\s*,\s*(0x[0-9a-fA-F]+)\s*,\s*"([^"]+)"\s*,\s*0x[0-9a-fA-F]+\s*\}')


def read_builds(path: Path) -> dict[tuple[int, int], str]:
    """(TimeDateStamp, SizeOfImage) -> build name, from kBuilds in src/game.cpp."""
    return {(int(m.group(1), 16), int(m.group(2), 16)): m.group(3) for m in BUILD.finditer(path.read_text("utf-8"))}


def read_needs(path: Path) -> list[dict]:
    needs = []
    for m in ENTRY.finditer(path.read_text(encoding="utf-8")):
        alt = None if m.group(5) == "nullptr" else m.group(5).strip('"')
        needs.append({"path": m.group(1), "milestone": m.group(2), "optional": m.group(3) == "true",
                      "use": m.group(4), "alt": alt})
    return needs


def name_of(path: str) -> tuple[str, str]:
    """('class' | 'function' | 'property', the name the exe holds)."""
    rest = path.split(".", 1)[1]  # after /Script/<package>.
    if "@" in rest:
        return "property", rest.split("@", 1)[1]
    if ":" in rest:
        return "function", rest.split(":", 1)[1]
    return "class", rest


def find(data: mmap.mmap, name: str) -> str:
    """'utf-8' / 'utf-16' when the name is there as a whole string, 'inside' if only within a longer one, ''."""
    a = name.encode("ascii")
    w = name.encode("utf-16-le")
    if data.find(b"\x00" + a + b"\x00") >= 0:
        return "utf-8"
    if data.find(b"\x00\x00" + w + b"\x00\x00") >= 0:
        return "utf-16"
    if data.find(a) >= 0 or data.find(w) >= 0:
        return "inside"
    return ""


def pe_build(data: mmap.mmap, builds: dict[tuple[int, int], str]) -> str:
    if data[:2] != b"MZ":
        return "not a PE file"
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\x00\x00":
        return "not a PE file"
    stamp = struct.unpack_from("<I", data, pe + 8)[0]
    size_of_image = struct.unpack_from("<I", data, pe + 24 + 56)[0]
    known = builds.get((stamp, size_of_image), "unknown: not one Zanzo was made on")
    return f"stamp {stamp:#x}, image size {size_of_image:#x}, build {known}"


def main() -> int:
    exe = Path(sys.argv[1] if len(sys.argv) > 1 else DEFAULT_EXE)
    try:
        needs = read_needs(NEEDS)
        builds = read_builds(GAME)
    except OSError as e:
        print(f"cannot read the sources: {e}")
        return 2
    if not needs:
        print(f"no entry found in {NEEDS}")
        return 2
    try:
        f = exe.open("rb")
    except OSError as e:
        print(f"cannot open {exe}: {e}")
        return 2
    with f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        print(f"{exe}\n{pe_build(data, builds)}\n")
        found = {n["path"]: find(data, name_of(n["path"])[1]) for n in needs}
    usable = True
    count = 0
    for n in needs:
        how = found[n["path"]]
        whole = how in ("utf-8", "utf-16")
        count += whole
        kind = name_of(n["path"])[0]
        if whole:
            state, note = "ok", f"{kind}, {how}"
        else:
            alt_ok = n["alt"] is not None and found.get(n["alt"]) in ("utf-8", "utf-16")
            if not n["optional"] and not alt_ok:
                usable = False
            state = "MISSING"
            note = kind + (", only inside a longer name" if how == "inside" else "")
            if n["alt"]:
                note += f" -> alternative {n['alt']} {'there' if alt_ok else 'MISSING too'}"
            else:
                note += " (optional)" if n["optional"] else " (REQUIRED)"
        print(f"{state:8} {n['milestone']} {n['path']}  [{note}]  {n['use']}")
    print(f"\n{count}/{len(needs)} found; "
          + ("every required name or its alternative is there" if usable else "A REQUIRED NAME IS MISSING"))
    return 0 if usable else 1


if __name__ == "__main__":
    sys.exit(main())
