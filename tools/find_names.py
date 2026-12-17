#!/usr/bin/env python3
"""List the names in the TEKKEN 8 exe on disk that contain some words: looking for what the game already has.

check_names.py checks the names Zanzo needs; this one searches, for instance for a native afterimage before
writing one (J1): python tools/find_names.py afterimage zanzo ghost trail silhouette

Nothing runs: the exe is only read, the same way as check_names.py (reflected classes are UTF-16 text, functions and
properties UTF-8). Assets (materials, effects) are not in the exe: Zanzo.log or FModel list those.

Usage: python tools/find_names.py WORD [WORD ...] [--exe PATH]
Standard library only (Python 3.8 or later). Exit code: 0 something found, 1 nothing found, 2 the exe cannot be read.
"""

from __future__ import annotations

import argparse
import mmap
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # check_names.py, also with python -I

from check_names import DEFAULT_EXE, read_names


def matches(names: frozenset[str], words: list[str]) -> list[str]:
    """Return the names that contain one of the words (case ignored), sorted."""
    lowered = [w.lower() for w in words]
    return sorted(n for n in names if any(w in n.lower() for w in lowered))


def main() -> int:
    """Search the exe given with --exe, or the default Steam one."""
    parser = argparse.ArgumentParser(description="List the names in the TEKKEN 8 exe that contain some words.")
    parser.add_argument("words", nargs="+", help="words to look for, case ignored")
    parser.add_argument("--exe", type=Path, default=DEFAULT_EXE, help="path to Polaris-Win64-Shipping.exe")
    args = parser.parse_args()
    exe: Path = args.exe
    words: list[str] = args.words
    try:
        f = exe.open("rb")
    except OSError as e:
        print(f"cannot open {exe}: {e}")
        return 2
    with f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        names = read_names(data)
        classes = matches(names.utf16, words)
        members = matches(names.utf8, words)
    print(f"{exe}\n\nUTF-16 names (reflected classes, among others): {len(classes)}")
    for n in classes:
        print(f"  {n}")
    print(f"\nUTF-8 names (functions, properties, among others): {len(members)}")
    for n in members:
        print(f"  {n}")
    return 0 if classes or members else 1


if __name__ == "__main__":
    sys.exit(main())
