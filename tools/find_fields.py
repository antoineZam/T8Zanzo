#!/usr/bin/env python3
"""Find where TEKKEN 8 keeps a fighter's state, in a recording made by Zanzo (record = 1 in Zanzo.ini).

The evade rule (src/evade.*) reads, in the player struct at every frame: the defender's sidestep state, the kind of
attack of the attacker, and the attack's outcome on the defender. TekkenBot (TEKKEN 8 fork) documents their values,
common to every character, at the offsets of an older build: this finds the offsets again on ours, as its update
script does (the vault's research note on the detection, section 2). A scene is played in Practice and recorded, then
each offset is compared with what the scene says it should hold. The scene is read in the fields Zanzo already knows
(move, input word):

- sidestep: up or down tapped from neutral starts a step; the state should be 15 within a few frames (28 if the step
  goes on as a sidewalk), and seldom elsewhere;
- attack: a button pressed starts an attack; its type should follow (0xA00005 high, 0x800002 mid, 0x200001 low,
  0x60000A throw...), and seldom be one of them elsewhere;
- contact: the other side's attack touches the fighter, or is blocked; the hit outcome should follow (1 or 2 blocked,
  10 to 19 hit), and be 0 at rest.

Each search lists its best offsets: how many events show the value, how often it is seen elsewhere, the values the
offset holds most, its distance to TekkenBot's offset moved by 0x28 (our move id is 0x28 past theirs: only a hint),
and the value at each event, to compare with what was played.

Where each fighter stands and faces is judged against the root component's location that each frame holds (cm, in
Unreal's world): a position is a float that follows one of its axes; the facing, an angle in radians that follows the
direction of the other side (fighters face each other when they walk, an attack turns toward the other side) and holds
while the fighter stands (in the first recording, an angle that follows the other side even then, at most 30 degrees
off, was the head's). Nothing is decided here: an offset goes into the mod once checked.

Usage: py tools/find_fields.py RECORDING [--top N]
Standard library only (Python 3.8 or later). Exit code: 0 read, 2 the file cannot be read or is not a recording.
"""

from __future__ import annotations

import argparse
import math
import struct
import sys
from array import array
from bisect import bisect_right
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Tuple

# The file, as src/recfile.h writes it (little-endian).
MAGIC = b"ZANZOREC"
VERSION = 1
HEADER = struct.Struct("<8s8I")  # magic, version, span, exe stamp, exe size, move, move frame, frame, input
HEADER_SIZE = 64
FRAME = struct.Struct("<3I")  # tag, number, milliseconds
FRAME_TAG = 0x4D52465A
SIDE = struct.Struct("<QII12dI")  # player, readable, flags, root and body poses, runs
WHOLE = 1
RUN = struct.Struct("<HH")  # first word, words

# The input word (src/track.h): directions in the low nibble, buttons above (1 0x4000, 2 0x8000, 3 0x1000, 4 0x2000).
UP, DOWN, DIRECTIONS = 0x1, 0x2, 0xF
BUTTONS = 0xF000
# TekkenBot's values (TEKKEN 8 fork), as src/evade.cpp reads them.
SIDESTEP, SIDEWALK = 15, 28
ATTACK_TYPES = {
    0xA00005: "high",
    0x800002: "mid",
    0x200001: "low",
    0x600004: "special mid",
    0xC00007: "unblockable",
    0x60000A: "throw",
}
# Its offsets on its build of October 2024, moved by 0x28 as our move id is (0x528 -> 0x550): a hint, not a rule.
HINTS = {"sidestep": 0x68C + 0x28, "attack": 0x4F1 + 0x28, "contact": 0x5F0 + 0x28}
# Frames after a press at which the whole struct is kept, to look for the attack types at any byte.
PROBES = (3, 8, 15)
TAP = 6  # frames up or down may be held in a sidestep's tap
NEAR, NEAR_LISTED = 0x80, 3  # candidates this close to TekkenBot's moved offset are listed even with a lower score
SAMPLED = 500  # frames the position and facing searches compare, spread over the recording
FIT = 0.999  # a position follows a root axis at least this well (correlation)
STILL = 0.05  # cm a frame: the fighter stands
ANGLE_LISTED = 4  # facing candidates listed

Changes = Tuple["array[int]", "array[int]"]  # frames where a value starts, and the values


class NotARecordingError(Exception):
    """The file is not a Zanzo recording, or not of this version."""


class CutShortError(Exception):
    """A frame does not fit in what is left of the file, or in its structs: the recording ends before it."""


# The most bytes of a player struct a header may give: the mod records 0x10000 (src/recfile.h); a file is untrusted,
# and its span sizes two arrays before anything else is read.
MAX_SPAN = 0x100000


@dataclass
class Side:
    """One side of the recording: its struct's words as they changed, where the fighter was, the structs kept."""

    changes: dict[int, Changes] = field(default_factory=dict)  # word -> when it changed, to what
    players: list[int] = field(default_factory=list)
    readable: list[int] = field(default_factory=list)
    poses: list[tuple[float, ...]] = field(default_factory=list)  # root location and rotation, body's, per frame
    probes: dict[int, bytes] = field(default_factory=dict)  # frame -> the whole struct

    def note(self, word: int, frame: int, value: int) -> None:
        """Record that `word` holds `value` from `frame` on."""
        entry = self.changes.get(word)
        if entry is None:
            entry = (array("I"), array("I"))
            self.changes[word] = entry
        entry[0].append(frame)
        entry[1].append(value)


@dataclass
class Recording:
    """A recording read back."""

    stamp: int
    span: int
    known: dict[str, int]  # our offsets of move, move_frame, frame, input
    sides: tuple[Side, Side]
    ms: list[int] = field(default_factory=list)  # per frame, since the recording started

    @property
    def frames(self) -> int:
        """Return how many frames it holds."""
        return len(self.ms)


def value_at(changes: Changes | None, frame: int) -> int:
    """Return the value at a frame (0 before the first change)."""
    if changes is None:
        return 0
    i = bisect_right(changes[0], frame) - 1
    return changes[1][i] if i >= 0 else 0


def series(changes: Changes | None, frames: int) -> list[int]:
    """Return the value at every frame."""
    out = [0] * frames
    if changes is None:
        return out
    starts, values = changes
    for k, start in enumerate(starts):
        end = starts[k + 1] if k + 1 < len(starts) else frames
        out[start:end] = [values[k]] * (end - start)
    return out


def floats_at(changes: Changes, frames: list[int]) -> array[float]:
    """Return a word's values at frames in order, read as 32-bit floats."""
    starts, values = changes
    words = array("I")
    k, held = 0, 0
    for f in frames:
        while k < len(starts) and starts[k] <= f:
            held = values[k]
            k += 1
        words.append(held)
    out = array("f")
    out.frombytes(words.tobytes())
    return out


def apply_runs(data: bytes, at: int, runs: int, state: array[int]) -> tuple[int, list[tuple[int, int]]]:
    """Apply a side's runs to its words; return where the frame goes on and the words that changed."""
    changed: list[tuple[int, int]] = []
    for _ in range(runs):
        first, count = RUN.unpack_from(data, at)
        at += RUN.size
        if first + count > len(state) or at + 4 * count > len(data):
            msg = f"a run of words {first} to {first + count} past the struct or the file"
            raise CutShortError(msg)
        values = array("I")
        values.frombytes(data[at : at + 4 * count])
        at += 4 * count
        if state[first : first + count] == values:
            continue
        for k, v in enumerate(values):
            if state[first + k] != v:
                state[first + k] = v
                changed.append((first + k, v))
    return at, changed


def read_side(data: bytes, at: int, side: Side, state: array[int], frame: int) -> int:
    """Read one side of a frame; return where the next one starts."""
    player, readable, flags, *rest = SIDE.unpack_from(data, at)
    at += SIDE.size
    runs = rest.pop()
    side.players.append(player)
    side.readable.append(readable)
    side.poses.append(tuple(rest))
    if flags & WHOLE:  # from 0s: a word left out is 0 now
        fresh = array("I", bytes(len(state) * 4))
        at, _ = apply_runs(data, at, runs, fresh)
        for word, (old, new) in enumerate(zip(state, fresh)):
            if old != new:
                side.note(word, frame, new)
        state[:] = fresh
        return at
    at, changed = apply_runs(data, at, runs, state)
    for word, value in changed:
        side.note(word, frame, value)
    return at


def check_header(span: int, known: dict[str, int]) -> None:
    """Refuse a struct size and offsets the reader cannot take: the file is untrusted."""
    if not 0 < span <= MAX_SPAN or span % 4:
        msg = f"a struct of {span} bytes (a multiple of 4, at most {MAX_SPAN:#x})"
        raise NotARecordingError(msg)
    outside = [name for name, offset in known.items() if offset % 4 or offset + 4 > span]
    if outside:
        msg = f"the {', '.join(outside)} offset(s) not a word of the {span:#x}-byte struct"
        raise NotARecordingError(msg)


def read(path: Path) -> Recording:
    """Read a recording; the structs are kept a few frames after each press (PROBES)."""
    data = path.read_bytes()
    if len(data) < HEADER_SIZE or data[:8] != MAGIC:
        msg = "not a Zanzo recording (no ZANZOREC header)"
        raise NotARecordingError(msg)
    _, version, span, stamp, _, move, move_frame, frame, word = HEADER.unpack_from(data)
    if version != VERSION:
        msg = f"recording version {version}, this tool reads version {VERSION}"
        raise NotARecordingError(msg)
    known = {"move": move, "move_frame": move_frame, "frame": frame, "input": word}
    check_header(span, known)
    rec = Recording(stamp, span, known, (Side(), Side()))
    states = (array("I", bytes(span)), array("I", bytes(span)))
    probe_at: tuple[set[int], set[int]] = (set(), set())
    buttons_before = [0, 0]
    at = HEADER_SIZE
    while at + FRAME.size <= len(data):
        tag, _, ms = FRAME.unpack_from(data, at)
        if tag != FRAME_TAG:
            break
        start, index = at, rec.frames
        try:
            at += FRAME.size
            for s in (0, 1):
                at = read_side(data, at, rec.sides[s], states[s], index)
        except (struct.error, CutShortError):  # cut short (the game closed while writing): the frames before are kept
            at = start
            break
        rec.ms.append(ms)
        for s in (0, 1):
            buttons = states[s][word // 4] & BUTTONS
            if buttons and not buttons_before[s]:
                probe_at[s].update(index + k for k in PROBES)
            buttons_before[s] = buttons
            if index in probe_at[s]:
                rec.sides[s].probes[index] = states[s].tobytes()
    return rec


# ---- the scene ----------------------------------------------------------------------------------------------------


def notation(word: int) -> str:
    """Return an input word as track::Show writes it: "df+1", "n"."""
    d = word & DIRECTIONS
    out = "".join(c for bit, c in ((UP, "u"), (DOWN, "d"), (0x4, "b"), (0x8, "f")) if d & bit) or "n"
    buttons = {0x4000: "1", 0x8000: "2", 0x1000: "3", 0x2000: "4"}
    out += "".join(f"+{name}" for bit, name in buttons.items() if word & bit)
    rest = word & ~DIRECTIONS & ~0xF000
    return out + (f"+{rest:#x}" if rest else "")


def taps(inputs: list[int]) -> list[int]:
    """Return the frames where a sidestep starts: up or down alone after a frame with neither, let go within TAP frames.

    Held longer it is a jump or a crouch; with a button, an attack (d+4): neither counts. A sidewalk starts with a tap.
    """
    out = []
    for i in range(1, len(inputs) - TAP):
        if inputs[i] & DIRECTIONS not in (UP, DOWN) or inputs[i - 1] & (UP | DOWN):
            continue
        after = inputs[i : i + TAP + 1]
        if any(w & BUTTONS for w in after) or all(w & (UP | DOWN) for w in after):
            continue
        out.append(i)
    return out


def presses(inputs: list[int]) -> list[int]:
    """Return the frames where a button is pressed after a frame without one."""
    return [i for i in range(1, len(inputs)) if inputs[i] & BUTTONS and not inputs[i - 1] & BUTTONS]


# ---- the searches -------------------------------------------------------------------------------------------------


@dataclass
class Candidate:
    """An offset and how its values follow the events."""

    offset: int
    events: int
    hits: int  # events whose window shows a wanted value
    elsewhere: float  # share of the frames showing one
    common: list[tuple[int, int]]  # its values held longest: (value, frames)
    at_events: list[int | None]  # the first wanted value of each event's window

    @property
    def score(self) -> float:
        """Return the share of events showing the value, less the share of frames showing it."""
        return self.hits / self.events - self.elsewhere if self.events else 0.0


@dataclass
class Search:
    """What a field should do: a wanted value within a window after each event."""

    name: str
    events: list[int]
    window: tuple[int, int]  # frames after the event
    wanted: Callable[[int], bool]


def first_wanted(changes: Changes, lo: int, hi: int, wanted: Callable[[int], bool]) -> int | None:
    """Return the first wanted value held between two frames, or None."""
    starts, values = changes
    k = bisect_right(starts, lo) - 1
    held = values[k] if k >= 0 else 0
    if wanted(held):
        return held
    for k2 in range(k + 1, len(starts)):
        if starts[k2] > hi:
            break
        if wanted(values[k2]):
            return values[k2]
    return None


def judge(offset: int, changes: Changes, frames: int, search: Search) -> Candidate:
    """Compare an offset's values with a search."""
    starts, values = changes
    held: Counter[int] = Counter()
    if not starts or starts[0] > 0:
        held[0] += starts[0] if starts else frames
    for k, start in enumerate(starts):
        held[values[k]] += (starts[k + 1] if k + 1 < len(starts) else frames) - start
    elsewhere = sum(n for v, n in held.items() if search.wanted(v)) / frames if frames else 0.0
    lo, hi = search.window
    at_events = [first_wanted(changes, e + lo, e + hi, search.wanted) for e in search.events]
    hits = sum(v is not None for v in at_events)
    return Candidate(offset, len(search.events), hits, elsewhere, held.most_common(5), at_events)


def unaligned(side: Side, offset: int) -> Changes:
    """Return the changes of the 32-bit value at a byte offset that is not a word's, from the two words it spans."""
    word, shift = divmod(offset, 4)
    low, high = side.changes.get(word), side.changes.get(word + 1)
    moments = sorted(set(low[0] if low else []) | set(high[0] if high else []))
    out: Changes = (array("I"), array("I"))
    last = None
    for f in moments:
        v = (value_at(low, f) >> (8 * shift) | value_at(high, f) << (32 - 8 * shift)) & 0xFFFFFFFF
        if v != last:
            out[0].append(f)
            out[1].append(v)
            last = v
    return out


def offsets_holding(side: Side, values: list[int]) -> list[int]:
    """Return the byte offsets where a kept struct holds one of the values (32 bits, any byte)."""
    patterns = [v.to_bytes(4, "little") for v in values]
    found = set()
    for struct_bytes in side.probes.values():
        for p in patterns:
            i = struct_bytes.find(p)
            while i >= 0:
                found.add(i)
                i = struct_bytes.find(p, i + 1)
    return sorted(found)


def search_words(side: Side, frames: int, search: Search) -> list[Candidate]:
    """Judge the words that ever hold a wanted value."""
    out = []
    for word, changes in side.changes.items():
        if any(search.wanted(v) for v in changes[1]):
            out.append(judge(word * 4, changes, frames, search))
    return out


def search_bytes(side: Side, frames: int, search: Search, values: list[int]) -> list[Candidate]:
    """Judge the byte offsets where a kept struct holds one of the values."""
    out = []
    for offset in offsets_holding(side, values):
        changes = side.changes.get(offset // 4) if offset % 4 == 0 else unaligned(side, offset)
        if changes is not None:
            out.append(judge(offset, changes, frames, search))
    return out


def best(candidates: list[Candidate], hint: int, top: int) -> list[Candidate]:
    """Return the best candidates (score first, then nearest the hint), then the best ones near the hint not listed.

    The score alone can miss the field: in game (2026-12-15) the hit outcome held its value for a whole reaction, more
    frames than flags that hold 1 for a few frames, and came seventh. TekkenBot's offset, moved, was 4 bytes away.
    """
    kept = sorted((c for c in candidates if c.hits), key=lambda c: (-c.score, abs(c.offset - hint)))
    listed = kept[:top]
    near = [c for c in kept[top:] if abs(c.offset - hint) <= NEAR]
    return listed + near[:NEAR_LISTED]


# ---- the report ---------------------------------------------------------------------------------------------------


def show_value(v: int | None) -> str:
    """Return a value as the report writes it."""
    if v is None:
        return "-"
    return ATTACK_TYPES.get(v, str(v) if v < 0x10000 else f"{v:#x}")


def show(title: str, side_name: str, found: list[Candidate], hint: int, labels: list[str]) -> None:
    """Print the best candidates of a search."""
    print(f"\n{title}, {side_name} (TekkenBot's offset + 0x28: {hint:#x})")
    if not found:
        print("  nothing: no offset holds a wanted value after these events")
        return
    print("  events: " + " | ".join(f"{i + 1}: {label}" for i, label in enumerate(labels)))
    for c in found:
        common = ", ".join(f"{show_value(v)} x{n}" for v, n in c.common)
        print(
            f"  {c.offset:#06x} ({c.offset - hint:+#x} from the hint): {c.hits}/{c.events} events, "
            f"{100 * c.elsewhere:.1f}% of the frames | most held: {common}"
        )
        print("      at each event: " + " ".join(show_value(v) for v in c.at_events))


def summary(rec: Recording, inputs: tuple[list[int], list[int]], moves: tuple[list[int], list[int]]) -> None:
    """Print what the recording holds."""
    seconds = rec.ms[-1] / 1000 if rec.ms else 0.0
    print(f"{rec.frames} frames over {seconds:.1f} s, exe stamp {rec.stamp:#x}, {rec.span:#x} bytes of each struct")
    for s, side in enumerate(rec.sides):
        players = sorted(set(side.players))
        changes = sum(1 for i in range(1, rec.frames) if moves[s][i] != moves[s][i - 1])
        bits: Counter[int] = Counter()
        for w in inputs[s]:
            for b in range(4, 32):
                if w >> b & 1:
                    bits[1 << b] += 1
        shown = ", ".join(f"{b:#x} x{n}" for b, n in sorted(bits.items()))
        print(
            f"P{s + 1}: struct(s) {', '.join(f'{p:#x}' for p in players)}, at least {min(side.readable, default=0):#x}"
            f" bytes readable, {changes} move changes, {len(side.changes)} words that change | input bits held: "
            f"{shown or 'none'}"
        )


def show_steps(rec: Recording, s: int, events: list[int]) -> None:
    """Print how far the fighter's root moved in the 20 frames after each tap (C5 and C6 will need positions)."""
    poses = [p for p in rec.sides[s].poses[: rec.frames] if not math.isnan(p[0])]
    if not poses:  # the first frames can have none: recorded before the match's components were found
        print(f"  P{s + 1}: no position in the recording (RECORD_POSES in Zanzo.log says why)")
        return
    poses = rec.sides[s].poses
    moved = []
    for e in events:
        a, b = poses[e], poses[min(e + 20, rec.frames - 1)]  # nan if the tap came before the first position
        moved.append(f"{math.hypot(b[0] - a[0], b[1] - a[1]):.0f}")
    yaws = [p[4] for p in poses if not math.isnan(p[4])]
    print(
        f"  P{s + 1}: root moved (cm, 20 frames after each tap): {' '.join(moved) or 'no tap'} | "
        f"root yaw from {min(yaws):.0f} to {max(yaws):.0f} degrees"
    )


@dataclass
class Scene:
    """What the recording says was played: each side's input word and move at every frame."""

    rec: Recording
    inputs: tuple[list[int], list[int]]
    moves: tuple[list[int], list[int]]

    def move_after(self, s: int, e: int) -> str:
        """Return the move a side plays a few frames after an event (the move a press starts)."""
        return str(self.moves[s][e + 3]) if e + 3 < self.rec.frames else "?"


def search_sidestep(scene: Scene, s: int, top: int) -> None:
    """Search a side's sidestep state: 15 after a tap."""
    events = taps(scene.inputs[s])
    step = Search("sidestep", events, (1, 15), lambda v: v == SIDESTEP)
    labels = [f"f{e} {notation(scene.inputs[s][e])} ({scene.move_after(s, e)})" for e in events]
    found = best(search_words(scene.rec.sides[s], scene.rec.frames, step), HINTS["sidestep"], top)
    show("SIDESTEP STATE (15 after a tap; 28 = sidewalk)", f"P{s + 1}", found, HINTS["sidestep"], labels)


def search_attack(scene: Scene, s: int, top: int) -> None:
    """Search a side's attack type: one of TekkenBot's after a press, at any byte."""
    events = presses(scene.inputs[s])
    attack = Search("attack", events, (1, 25), lambda v: v in ATTACK_TYPES)
    labels = [f"f{e} {notation(scene.inputs[s][e])} ({scene.move_after(s, e)})" for e in events]
    side = scene.rec.sides[s]
    found = best(search_bytes(side, scene.rec.frames, attack, list(ATTACK_TYPES)), HINTS["attack"], top)
    show("ATTACK TYPE (after a press of this side)", f"P{s + 1}", found, HINTS["attack"], labels)


def search_contact(scene: Scene, s: int, top: int) -> None:
    """Search a side's hit outcome: 1 to 19 after the other side's press."""
    other = 1 - s
    events = presses(scene.inputs[other])
    contact = Search("contact", events, (1, 40), lambda v: 1 <= v <= 19)
    labels = [f"f{e} P{other + 1} {notation(scene.inputs[other][e])}" for e in events]
    found = best(search_words(scene.rec.sides[s], scene.rec.frames, contact), HINTS["contact"], top)
    show(f"HIT OUTCOME (after a press of P{other + 1})", f"P{s + 1}", found, HINTS["contact"], labels)


def line_fit(xs: list[float], ys: array[float]) -> tuple[float, float, float]:
    """Return the correlation, slope and intercept of ys against xs (0s if either is constant)."""
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    syy = sum((y - my) ** 2 for y in ys)
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    if sxx <= 0 or syy <= 0:
        return 0.0, 0.0, 0.0
    slope = sxy / sxx
    return sxy / math.sqrt(sxx * syy), slope, my - slope * mx


def follows(angles: array[float], toward: list[float]) -> tuple[float, int, float]:
    """Return how well angles (radians) follow directions, either way round: 0 to 1, the sign, the mean gap (deg)."""
    best = (0.0, 1, 0.0)
    for sign in (1, -1):
        c = sum(math.cos(sign * a - t) for a, t in zip(angles, toward))
        s = sum(math.sin(sign * a - t) for a, t in zip(angles, toward))
        if math.hypot(c, s) / len(toward) > best[0]:
            best = (math.hypot(c, s) / len(toward), sign, math.degrees(math.atan2(s, c)))
    return best


@dataclass
class Angle:
    """How an angle word of one side follows the other side's direction, and holds while the side stands."""

    follows: float  # 0 to 1
    sign: int  # Unreal's yaw is the value (1) or minus it (-1)
    gap: float  # degrees off the other side's direction, on average
    held: float  # share of the frames standing it does not change on

    def show(self) -> str:
        """Return it as the report writes it."""
        way = "-value" if self.sign < 0 else "value"
        return f"yaw = {way}, follows {self.follows:.3f} (off by {self.gap:+.1f} deg), held {100 * self.held:.0f}%"


def search_where(rec: Recording, s: int) -> dict[int, Angle]:
    """Print the floats that follow a side's root location (where it stands); return its angles toward the other."""
    side, other = rec.sides[s], rec.sides[1 - s]
    known = [f for f in range(rec.frames) if not (math.isnan(side.poses[f][0]) or math.isnan(other.poses[f][0]))]
    if len(known) < 2:
        print(f"  P{s + 1}: no position in the recording (RECORD_POSES in Zanzo.log says why)")
        return {}
    frames = known[:: max(1, len(known) // SAMPLED)]
    root = [[side.poses[f][k] for f in frames] for k in range(3)]
    toward = [math.atan2(other.poses[f][1] - side.poses[f][1], other.poses[f][0] - side.poses[f][0]) for f in frames]
    still = [
        g for f, g in zip(known, known[1:]) if g == f + 1 and math.dist(side.poses[f][:2], side.poses[g][:2]) < STILL
    ]
    positions: dict[str, list[tuple[float, str]]] = {axis: [] for axis in "xyz"}
    angles: dict[int, Angle] = {}
    for word, changes in side.changes.items():
        v = floats_at(changes, frames)
        if not all(math.isfinite(x) for x in v) or max(v) - min(v) < 1e-3:
            continue
        for k, axis in enumerate("xyz"):
            r, slope, intercept = line_fit(root[k], v)
            if abs(r) >= FIT:
                positions[axis].append(
                    (abs(r), f"{word * 4:#06x} = {slope:.3f} x {axis} {intercept:+.1f} (r {r:+.5f})")
                )
        if max(abs(x) for x in v) <= math.pi + 0.01:
            changed = set(changes[0])
            held = sum(f not in changed for f in still) / len(still) if still else 0.0
            angles[word * 4] = Angle(*follows(v, toward), held)
    for axis, found in positions.items():
        best_two = " | ".join(text for _, text in sorted(found, reverse=True)[:2])
        print(f"  P{s + 1} root {axis}: {best_two or 'no float follows it'}")
    return angles


def search_facing(angles: list[dict[int, Angle]]) -> None:
    """Print the angles (radians) that follow the other side and hold while standing, on the side that shows it best.

    A side that stands while the other one goes around it (the dummy) keeps its facing: only a side that acts shows the
    facing following the other side. The same offset is the facing of both sides.
    """
    print("  facing (an angle in radians: follows the other side's direction, held on the frames standing):")
    offsets = set().union(*angles)
    score = {o: max(a[o].follows * a[o].held for a in angles if o in a) for o in offsets}
    for o in sorted(offsets, key=lambda o: -score[o])[:ANGLE_LISTED]:
        sides = " | ".join(f"P{s + 1} {a[o].show()}" if o in a else f"P{s + 1} -" for s, a in enumerate(angles))
        print(f"    {o:#06x}: {sides}")


def report(rec: Recording, top: int) -> None:
    """Print the summary, the three searches and where each side stands and faces."""
    word = {name: offset // 4 for name, offset in rec.known.items()}
    inputs = [series(rec.sides[s].changes.get(word["input"]), rec.frames) for s in (0, 1)]
    moves = [series(rec.sides[s].changes.get(word["move"]), rec.frames) for s in (0, 1)]
    scene = Scene(rec, (inputs[0], inputs[1]), (moves[0], moves[1]))
    summary(rec, scene.inputs, scene.moves)
    print("\nWhere the fighters are (root component):")
    for s in (0, 1):
        show_steps(rec, s, taps(inputs[s]))
    for s in (0, 1):
        search_sidestep(scene, s, top)
        search_attack(scene, s, top)
        search_contact(scene, s, top)
    print("\nWHERE THEY STAND AND FACE (against the root component's location, cm, and the other side's direction)")
    search_facing([search_where(rec, s) for s in (0, 1)])


def main() -> int:
    """Read the recording given and report."""
    parser = argparse.ArgumentParser(
        description="Find the sidestep, attack, contact, position and facing fields in a Zanzo recording."
    )
    parser.add_argument("recording", type=Path, help="a Zanzo-<date>-<time>.rec file")
    parser.add_argument("--top", type=int, default=6, help="offsets listed per search (default 6)")
    args = parser.parse_args()
    path: Path = args.recording
    try:
        rec = read(path)
    except (OSError, NotARecordingError) as e:
        print(f"cannot read {path}: {e}")
        return 2
    report(rec, args.top)
    return 0


if __name__ == "__main__":
    sys.exit(main())
