#!/usr/bin/env python3
"""Check find_fields.py's reader on recordings made here, good and malformed.

A recording is untrusted input: a header whose struct size is not a multiple of 4, too large, or whose known offsets
fall outside the struct is "not a recording" (exit code 2, no traceback, nothing allocated from it); a frame whose run
of words goes past the struct or past the file ends the recording there, the frames before it kept; a frame that
starts again from 0s reads as one.

Usage: python tools/find_fields_test.py (tools/xcheck.sh runs it). Standard library only. Exit code: 0 all ok, 1 a check
failed.
"""

from __future__ import annotations

import contextlib
import io
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # find_fields.py, also with python -I

import find_fields as ff

FAILS = 0
OFFSETS = (0x10, 0x14, 0x18, 0x1C)  # move, move frame, frame, input: words of a 0x100-byte struct
BUTTON_1 = 0x4000


def check(what: str, *, ok: bool) -> None:
    """Print the check's outcome, count a failure."""
    global FAILS  # noqa: PLW0603
    print(f"{'ok  ' if ok else 'FAIL'} {what}")
    FAILS += not ok


def header(span: int = 0x100, offsets: tuple[int, int, int, int] = OFFSETS) -> bytes:
    """Return a recording's header."""
    head = ff.HEADER.pack(ff.MAGIC, ff.VERSION, span, 0x1234, 0x5678, *offsets)
    return head + bytes(ff.HEADER_SIZE - len(head))


def side(runs: list[tuple[int, list[int]]], *, whole: bool = False) -> bytes:
    """Return one side of a frame: the player struct's address, its runs of words (first word, values)."""
    out = ff.SIDE.pack(0x1000, 0x100, ff.WHOLE if whole else 0, *([0.0] * 12), len(runs))
    for first, values in runs:
        out += ff.RUN.pack(first, len(values)) + struct.pack(f"<{len(values)}I", *values)
    return out


def frame(number: int, p1: bytes, p2: bytes) -> bytes:
    """Return a frame: its tag, number and time, then both sides."""
    return ff.FRAME.pack(ff.FRAME_TAG, number, 16 * number) + p1 + p2


def read(data: bytes) -> ff.Recording | str:
    """Return the recording read from these bytes, or why it is not one."""
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "test.rec"
        path.write_bytes(data)
        try:
            return ff.read(path)
        except ff.NotARecordingError as e:
            return str(e)


def exit_code(data: bytes) -> tuple[int, str]:
    """Return what main() returns for a file of these bytes, and what it printed."""
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "test.rec"
        path.write_bytes(data)
        argv, sys.argv = sys.argv, ["find_fields.py", str(path)]
        printed = io.StringIO()
        try:
            with contextlib.redirect_stdout(printed):
                code = ff.main()
        finally:
            sys.argv = argv
        return code, printed.getvalue()


def main() -> int:
    """Run the checks."""
    input_word = OFFSETS[3] // 4
    good = header() + frame(0, side([(input_word, [BUTTON_1])], whole=True), side([], whole=True))
    for n in range(1, 5):
        good += frame(n, side([(input_word, [0])] if n == 1 else [], whole=n == 2), side([]))
    rec = read(good)
    check(
        "a good recording: 5 frames, P1's input word changed twice",
        ok=isinstance(rec, ff.Recording)
        and rec.frames == 5
        and list(rec.sides[0].changes[input_word][1]) == [BUTTON_1, 0],
    )
    probe = rec.sides[0].probes.get(3) if isinstance(rec, ff.Recording) else None
    check(
        "a frame from 0s again: the struct (0x100 bytes) kept 3 frames after the press",
        ok=probe is not None and len(probe) == 0x100,
    )

    for what, data in (
        ("a struct of 6 bytes", header(span=6)),
        ("a struct of 4 GiB", header(span=0xFFFFFFFC)),
        ("the input word past the struct", header(offsets=(0x10, 0x14, 0x18, 0x2964))),
        ("an offset that is not a word", header(offsets=(0x11, 0x14, 0x18, 0x1C))),
    ):
        said = read(data)
        check(f"{what}: not a recording ({said})", ok=isinstance(said, str))
        code, printed = exit_code(data)
        check(f"{what}: exit code 2, said without a traceback", ok=code == 2 and printed.startswith("cannot read"))

    past_struct = good[: ff.HEADER_SIZE] + frame(0, side([(0x3F, [1, 2])]), side([]))  # words 0x3F-0x40 of 0x40
    rec = read(past_struct + good[ff.HEADER_SIZE :])
    check("a run past the struct: the recording ends there", ok=isinstance(rec, ff.Recording) and rec.frames == 0)
    rec = read(good + frame(5, side([(input_word, [1, 2, 3])]), side([]))[:-6])
    check(
        "a run past the file's end: cut short, the 5 frames before kept",
        ok=isinstance(rec, ff.Recording) and rec.frames == 5,
    )

    print("all ok" if not FAILS else "FAILED")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
