#!/usr/bin/env python3
"""Look in the TEKKEN 8 exe on disk for the Unreal names Zanzo needs (the list in src/needs.cpp).

Nothing runs: the exe is only read. The engine's generated registration code keeps a reflected class's C++ name as
UTF-16 text (UPoseableMeshComponent, AActor: the engine drops that first letter when it registers the class), and a
function's or a property's name as UTF-8 text, each between zero bytes. The exe is read once into the sets of such
whole names; a needed name missing from both is then looked for inside longer strings, and reported as such (it is
probably not there). The running game has the last word: Zanzo.log lists the same names, found by reflection (UNREAL
lines).

Usage: python tools/check_names.py [path to Polaris-Win64-Shipping.exe]
Standard library only (Python 3.8 or later). Exit code: 0 every required name (or its alternative) found,
1 a required one missing, 2 the exe or the sources cannot be read.
"""

from __future__ import annotations

import mmap
import re
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

DEFAULT_EXE = Path(
    r"C:\Program Files (x86)\Steam\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64\Polaris-Win64-Shipping.exe"
)
SRC = Path(__file__).resolve().parent.parent / "src"
NEEDS = SRC / "needs.cpp"  # All(): one entry per need
GAME = SRC / "game.cpp"  # kBuilds: the builds Zanzo was made on

ENTRY = re.compile(
    r'\{\s*"(/Script/[^"]+)"\s*,\s*"(J\d)"\s*,\s*(true|false)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*(nullptr|"[^"]*")\s*\}',
    re.DOTALL,
)
BUILD = re.compile(r'\{\s*(0x[0-9a-fA-F]+)\s*,\s*(0x[0-9a-fA-F]+)\s*,\s*"([^"]+)"\s*,\s*0x[0-9a-fA-F]+\s*\}')
# Whole names in the exe: an identifier between zero bytes, in UTF-8 or in UTF-16.
UTF8_NAME = re.compile(rb"(?<=\x00)[A-Za-z_][A-Za-z0-9_]{0,127}(?=\x00)")
UTF16_NAME = re.compile(rb"(?<=\x00\x00)[A-Za-z_]\x00(?:[A-Za-z0-9_]\x00){0,127}(?=\x00\x00)")
WHOLE = ("utf-8", "utf-16")
# A reflected class's C++ name: its Unreal name after U (an object) or A (an actor).
CLASS_PREFIXES = ("U", "A")


@dataclass(frozen=True)
class Need:
    """One entry of src/needs.cpp."""

    path: str  # /Script/Engine.Actor (class), ...Actor:AddComponentByClass (function), ...Actor@RootComponent
    milestone: str
    optional: bool
    use: str
    alt: str | None

    @property
    def kind(self) -> str:
        """Class, function or property."""
        rest = self.path.split(".", 1)[1]
        return "property" if "@" in rest else "function" if ":" in rest else "class"

    @property
    def name(self) -> str:
        """The Unreal name: the part after the last '.', ':' or '@'."""
        return re.split(r"[.:@]", self.path)[-1]

    @property
    def exe_names(self) -> tuple[str, ...]:
        """The names the exe may hold for it: a class's possible C++ names, a function's or a property's own."""
        return tuple(p + self.name for p in CLASS_PREFIXES) if self.kind == "class" else (self.name,)


@dataclass(frozen=True)
class Names:
    """The whole names in the exe, and the exe itself for the names found nowhere else."""

    utf8: frozenset[str]
    utf16: frozenset[str]
    data: mmap.mmap

    def find(self, need: Need) -> tuple[str, str]:
        """Return how the need is in the exe, and under which name.

        'utf-8' / 'utf-16' and the name when one of its names is there whole, 'inside' if only within a longer string,
        else ''.
        """
        for name in need.exe_names:
            if name in self.utf8:
                return "utf-8", name
            if name in self.utf16:
                return "utf-16", name
        inside = any(
            self.data.find(name.encode("ascii")) >= 0 or self.data.find(name.encode("utf-16-le")) >= 0
            for name in need.exe_names
        )
        return ("inside" if inside else ""), ""


def read_needs(path: Path) -> list[Need]:
    """Return the entries of All() in src/needs.cpp."""
    return [
        Need(m[1], m[2], m[3] == "true", m[4], None if m[5] == "nullptr" else m[5].strip('"'))
        for m in ENTRY.finditer(path.read_text("utf-8"))
    ]


def read_builds(path: Path) -> dict[tuple[int, int], str]:
    """(TimeDateStamp, SizeOfImage) -> build name, from kBuilds in src/game.cpp."""
    return {(int(m[1], 16), int(m[2], 16)): m[3] for m in BUILD.finditer(path.read_text("utf-8"))}


def read_names(data: mmap.mmap) -> Names:
    """Read the exe once: every whole name in it."""
    utf8 = frozenset(m.decode("ascii") for m in UTF8_NAME.findall(data))
    utf16 = frozenset(m.decode("utf-16-le") for m in UTF16_NAME.findall(data))
    return Names(utf8, utf16, data)


def pe_build(data: mmap.mmap, builds: dict[tuple[int, int], str]) -> str:
    """Describe the exe: compile stamp, image size and build name."""
    if data[:2] != b"MZ":
        return "not a PE file"
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe : pe + 4] != b"PE\x00\x00":
        return "not a PE file"
    stamp = struct.unpack_from("<I", data, pe + 8)[0]
    size_of_image = struct.unpack_from("<I", data, pe + 24 + 56)[0]
    known = builds.get((stamp, size_of_image), "unknown: not one Zanzo was made on")
    return f"stamp {stamp:#x}, image size {size_of_image:#x}, build {known}"


def report(needs: list[Need], names: Names) -> bool:
    """Print one line per need and the count; True when every required need, or its alternative, is there."""
    found = {n.path: names.find(n) for n in needs}
    usable = True
    for n in needs:
        how, as_name = found[n.path]
        if how in WHOLE:
            state, note = "ok", f"{n.kind}, {how}" + (f", as {as_name}" if as_name != n.name else "")
        else:
            alt_ok = n.alt is not None and found.get(n.alt, ("", ""))[0] in WHOLE
            usable = usable and (n.optional or alt_ok)
            state = "MISSING"
            note = n.kind + (", only inside a longer name" if how == "inside" else "")
            if n.alt:
                note += f" -> alternative {n.alt} {'there' if alt_ok else 'MISSING too'}"
            else:
                note += " (optional)" if n.optional else " (REQUIRED)"
        print(f"{state:8} {n.milestone} {n.path}  [{note}]  {n.use}")
    count = sum(how in WHOLE for how, _ in found.values())
    verdict = "every required name or its alternative is there" if usable else "A REQUIRED NAME IS MISSING"
    print(f"\n{count}/{len(needs)} found; {verdict}")
    return usable


def main() -> int:
    """Check the exe given on the command line, or the default Steam one."""
    exe = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_EXE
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
        return 0 if report(needs, read_names(data)) else 1


if __name__ == "__main__":
    sys.exit(main())
