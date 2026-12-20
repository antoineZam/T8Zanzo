#!/usr/bin/env python3
"""Check make_mist.py's textures: their sizes and channels, and that the mist is what a body texture must be.

The mist wraps without a seam on both axes (the step across an edge is no larger than a step inside), is isotropic
(as rough along x as along y), low in frequency (little energy past 64 cycles per tile: no flicker without mips),
covers about the share asked, is the near-black colour in RGB with the opacity in the alpha, gamma-encoded as asked;
the flipbook loops (its last frame leads into the first as smoothly as one frame into the next) and changes; the
checkerboard and the UV gradient are what their names say; the PNGs read back as written; the same arguments give the
same bytes; the images mist/ ships are the ones its defaults make.

Usage: python tools/make_mist_test.py (tools/xcheck.sh runs it). Needs numpy, as make_mist.py does. Exit code: 0 all
ok, 1 a check failed.
"""

from __future__ import annotations

import struct
import sys
import tempfile
from dataclasses import replace
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))  # make_mist.py, also with python -I

import make_mist as mm

FAILS = 0
COLOUR = (0x0B, 0x0A, 0x10)


def check(what: str, *, ok: bool) -> None:
    """Print the check's outcome, count a failure."""
    global FAILS  # noqa: PLW0603
    print(f"{'ok  ' if ok else 'FAIL'} {what}")
    FAILS += not ok


def seam_ratio(a: mm.Floats, axis: int) -> float:
    """Return the mean step across the wrap edge over the largest mean step between two neighbouring lines inside.

    A tileable field's edge is one more line boundary (about 1 at most); a seam stands out far above every one of them.
    """
    inside = float(np.abs(np.diff(a, axis=axis)).mean(axis=1 - axis).max())
    first, last = np.take(a, 0, axis=axis), np.take(a, -1, axis=axis)
    return float(np.abs(first - last).mean()) / inside


def high_share(a: mm.Floats, above: float) -> float:
    """Return the share of the field's energy (its mean left out) past `above` cycles per tile."""
    size = a.shape[0]
    power = np.abs(np.fft.fft2(a - a.mean())) ** 2
    f = np.fft.fftfreq(size) * size
    cycles = np.hypot(f[:, None], f[None, :])
    return float(power[cycles > above].sum() / power.sum())


def check_files() -> None:
    """Check the files written: names, sizes, channels, determinism, colour."""
    mist = mm.Mist(size=256, frames=6)
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder)
        written = mm.write_all(out, mist, COLOUR, 2.2)
        names = {p.name for p in written}
        expected = {
            "Zanzo_test_checker.png",
            "Zanzo_test_uv.png",
            "Zanzo_mist.png",
            "Zanzo_mist_grey.png",
            "Zanzo_mist_preview.png",
            "Zanzo_mist_flip_preview.png",
        } | {f"Zanzo_mist_flip_{f:02d}.png" for f in range(6)}
        check(f"every output written ({len(names)})", ok=names == expected)
        shapes = {name: mm.read_png((out / name).read_bytes()).shape for name in names}
        check(
            "sizes and channels as written: " + str(sorted(shapes.items())[:3]),
            ok=shapes["Zanzo_mist.png"] == (256, 256, 4)
            and shapes["Zanzo_mist_grey.png"] == (256, 256, 1)
            and shapes["Zanzo_test_checker.png"] == (256, 256, 3)
            and shapes["Zanzo_test_uv.png"] == (256, 256, 3)
            and shapes["Zanzo_mist_preview.png"] == (512, 512, 3)
            and shapes["Zanzo_mist_flip_preview.png"] == (512, 1024, 3)
            and shapes["Zanzo_mist_flip_05.png"] == (256, 256, 4),
        )
        again = Path(folder) / "again"
        mm.write_all(again, mist, COLOUR, 2.2)
        check(
            "the same arguments give the same bytes",
            ok=all((out / n).read_bytes() == (again / n).read_bytes() for n in names),
        )
        rgba = mm.read_png((out / "Zanzo_mist.png").read_bytes())
        check("RGB is the mist's colour everywhere", ok=bool((rgba[..., :3] == COLOUR).all()))
        grey = mm.read_png((out / "Zanzo_mist_grey.png").read_bytes())
        check("the grey version holds the same opacity", ok=bool((grey[..., 0] == rgba[..., 3]).all()))


def check_mist() -> None:
    """Check the still mist: size, tiling, isotropy, frequency, coverage, gamma."""
    still = mm.mist_opacity(mm.Mist())
    check(f"the default mist is 512 x 512 ({still.shape})", ok=still.shape == (512, 512))
    for axis, name in ((1, "left / right"), (0, "top / bottom")):
        r = seam_ratio(still, axis)
        check(f"no seam {name}: the step across the edge is {r:.2f} x the largest inside", ok=r <= 1.2)
    cropped = still[100:400, 50:450]  # not a whole tile: its edges do not meet
    r = min(seam_ratio(cropped, 0), seam_ratio(cropped, 1))
    check(f"and a crop of it, which does not tile, shows its seams ({r:.2f})", ok=r > 2)
    dx = float(np.abs(np.diff(still, axis=1)).mean())
    dy = float(np.abs(np.diff(still, axis=0)).mean())
    check(f"isotropic: as rough along x as along y ({dx / dy:.2f})", ok=0.75 < dx / dy < 1.33)
    share = high_share(still, 64)
    check(f"low frequency: {share:.4f} of the energy past 64 cycles per tile", ok=share < 0.01)
    covered = float((still > 0.5).mean())
    check(f"covers about half the tile ({covered:.2f})", ok=0.4 < covered < 0.6)
    check(
        "the opacity spans 0 to 1 with half-tones",
        ok=still.min() == 0 and still.max() == 1 and float(((still > 0.1) & (still < 0.9)).mean()) > 0.15,
    )
    thin = mm.mist_opacity(replace(mm.Mist(), coverage=0.3))
    check(
        f"a coverage of 0.3 covers less ({float((thin > 0.5).mean()):.2f})", ok=0.25 < float((thin > 0.5).mean()) < 0.35
    )

    # Gamma: stored as v^(1/gamma); gamma 1 stores v.
    linear, encoded = mm.rgba(still, COLOUR, 1.0)[..., 3], mm.rgba(still, COLOUR, 2.2)[..., 3]
    back = (encoded.astype(np.float64) / 255) ** 2.2 * 255
    check(
        "gamma 2.2 stores v^(1/2.2), lighter in the mid-tones, the same at 0 and 1",
        ok=bool(np.abs(back - linear).max() < 6 and (encoded >= linear).all() and encoded.mean() > linear.mean()),
    )


def check_flipbook() -> None:
    """Check that the flipbook loops, moves and tiles."""
    frames = mm.flipbook_opacity(replace(mm.Mist(size=128), frames=8))
    steps = [float(np.abs(frames[i + 1] - frames[i]).mean()) for i in range(7)]
    wrap = float(np.abs(frames[0] - frames[-1]).mean())
    check(
        f"the flipbook loops: last to first {wrap:.3f}, frame to frame {min(steps):.3f} to {max(steps):.3f}",
        ok=wrap < 1.5 * max(steps) and min(steps) > 0.01,
    )
    check(
        "each frame tiles",
        ok=all(seam_ratio(frames[i], a) <= 1.2 for i in range(8) for a in (0, 1)),
    )


def check_test_textures() -> None:
    """Check the UV gradient and the numbered checkerboard."""
    uv = mm.uv_gradient(64)
    check(
        "UV: R = U from 0 at the left to 255 at the right, G = V from 0 at the top to 255 at the bottom, B = 0",
        ok=bool(
            (uv[:, 0, 0] == 0).all()
            and (uv[:, -1, 0] == 255).all()
            and (uv[0, :, 1] == 0).all()
            and (uv[-1, :, 1] == 255).all()
            and (np.diff(uv[0, :, 0].astype(int)) > 0).all()
            and not uv[..., 2].any()
        ),
    )
    board = mm.checkerboard(512)
    cell = 64
    corners = [int(board[r * cell + 2, c * cell + 2, 0]) for r, c in ((0, 0), (0, 1), (1, 0), (1, 1))]
    inked = [
        len(np.unique(board[r * cell : (r + 1) * cell, c * cell : (c + 1) * cell, 0])) == 2
        for r in range(8)
        for c in range(8)
    ]
    check(
        f"checkerboard: cells alternate ({corners}), each holds its number",
        ok=corners == [215, 60, 60, 215] and all(inked),
    )
    differ = len(
        {board[r * cell : (r + 1) * cell, c * cell : (c + 1) * cell].tobytes() for r in range(8) for c in range(8)}
    )
    check(f"checkerboard: every cell different ({differ} of 64)", ok=differ == 64)


def check_png() -> None:
    """Check that what is not a PNG this tool writes is refused."""
    for data, why in ((b"nope", "not a PNG"), (mm.PNG_SIGNATURE, "a PNG with no chunk")):
        try:
            mm.read_png(data)
            refused = False
        except (ValueError, struct.error):
            refused = True
        check(f"read_png refuses {why}", ok=refused)
    try:
        mm.png_bytes(np.zeros((2, 2, 5), np.uint8))
        refused = False
    except ValueError:
        refused = True
    check("png_bytes refuses 5 channels", ok=refused)


def check_shipped() -> None:
    """Check the images the repository ships in mist/ (build.bat copies them next to Zanzo.asi): make_mist.py's.

    The ones its defaults write, previews left out, each the same pixels give or take 1 (another numpy may round an
    FFT's last bit otherwise).
    """
    shipped = Path(__file__).resolve().parent.parent / "mist"
    names = {p.name for p in shipped.glob("*.png")}
    expected = {
        "Zanzo_test_checker.png",
        "Zanzo_test_uv.png",
        "Zanzo_mist.png",
        "Zanzo_mist_grey.png",
    } | {f"Zanzo_mist_flip_{f:02d}.png" for f in range(mm.Mist().frames)}
    check(f"mist/ ships the default images, no preview ({len(names)})", ok=names == expected)
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder)
        mm.write_all(out, mm.Mist(), COLOUR, 2.2)
        worst = 0
        for name in sorted(names & expected):
            a = mm.read_png((shipped / name).read_bytes()).astype(np.int16)
            b = mm.read_png((out / name).read_bytes()).astype(np.int16)
            worst = max(worst, 256 if a.shape != b.shape else int(np.abs(a - b).max()))
        check(f"mist/'s images are make_mist.py's defaults (largest difference {worst})", ok=worst <= 1)


def main() -> int:
    """Run the checks."""
    check_shipped()
    check_files()
    check_mist()
    check_flipbook()
    check_test_textures()
    check_png()

    print("all ok" if not FAILS else "FAILED")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
