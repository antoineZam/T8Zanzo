#!/usr/bin/env python3
"""Make the black mist textures of Zanzo's afterimage, and the test textures that show how a base reads one.

The game only runs its own compiled shaders: the mist is an image put in a texture parameter of one of its materials
(black mist plan, step M1). What a texture must be for that, and how it is made here:

- tileable on both axes and isotropic: every character's UVs are cut into islands, laid out differently; a pattern with
  a direction or a shape shows the seams. The noise is made in the frequency domain (white noise shaped by a radial
  spectrum, then an inverse FFT): whole cycles per tile only, so it wraps exactly, and the same at every angle;
- low frequency: a texture imported at run time has no mips, fine detail flickers when the fighter is small on screen.
  The spectrum stops softly at `--detail` cycles per tile (a Gaussian roll-off: the slight blur is built in);
- churning smoke rather than clouds: the coordinates are warped by two slower noises of the same kind, then the
  opacity is shaped (dense blobs, wide clear gaps, soft edges);
- a near-black colour in RGB (#0B0A10: a hint of violet reads on dark stages), the opacity in the alpha, optionally
  gamma-encoded (the imported texture is likely sRGB: an opacity read through sRGB comes out darker in the mid-tones);
- a looping flipbook: the same noise with time as a third periodic axis (whole cycles per loop), so the last frame
  leads into the first.

Outputs, in the output folder (made if missing):
  Zanzo_test_checker.png   an 8 x 8 checkerboard, each cell numbered 0..63 from the top left (row by row): which part of
                           the texture lands where, how it tiles and is mirrored on each character
  Zanzo_test_uv.png        R = U (0 at the left, 255 at the right), G = V (0 at the top, 255 at the bottom), B = 0
  Zanzo_mist.png           the mist: RGB the colour, A the opacity (RGBA)
  Zanzo_mist_grey.png      the same opacity as grey levels, opaque (for a base that reads one channel)
  Zanzo_mist_preview.png   the mist tiled 2 x 2 over dark grey, as it will be seen: seams and repeats show there
  Zanzo_mist_flip_NN.png   the flipbook's frames (with --frames N, N > 1), RGBA as Zanzo_mist.png
  Zanzo_mist_flip_preview.png  the flipbook's frames over dark grey, 4 a row, in order

Usage: python tools/make_mist.py [--out DIR] [--size 512] [--seed 7] [--frames 16] [--detail 20] [--warp 0.05]
       [--coverage 0.5] [--softness 1.3] [--churn 1.5] [--gamma 2.2] [--color 0B0A10]
Needs numpy (pip install numpy); PNGs are written with the standard library (zlib). Python 3.8 or later. Deterministic:
the same arguments give the same files. Exit code: 0 written, 2 bad arguments.
"""

from __future__ import annotations

import argparse
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import numpy.typing as npt

Floats = npt.NDArray[np.float64]
Bytes = npt.NDArray[np.uint8]

DARK_GREY = (0x3A, 0x3A, 0x40)  # the preview's background: how the mist is seen on a dark stage
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_COLOUR_TYPES = {1: 0, 2: 4, 3: 2, 4: 6}  # channels -> PNG colour type: grey, grey + alpha, RGB, RGBA

# Digits 0-9 in a 3 x 5 font, row by row from the top (1 = ink).
DIGITS = (
    "111101101101111",
    "010110010010111",
    "111001111100111",
    "111001111001111",
    "101101111001001",
    "111100111001111",
    "111100111101111",
    "111001010010010",
    "111101111101111",
    "111101111001111",
)


@dataclass(frozen=True)
class Mist:
    """How the mist looks: its detail, its warp, how much of the tile it covers, its loop."""

    size: int = 512  # pixels a side
    seed: int = 7
    detail: float = 20.0  # cycles per tile where the spectrum has rolled off (higher: finer, more flicker)
    warp: float = 0.05  # how far the coordinates are pushed, in tiles
    coverage: float = 0.5  # the share of the tile that is mist more than half opaque
    softness: float = 1.3  # how wide the mist's edges are (higher: more half-tones, a softer mist)
    frames: int = 16  # flipbook frames (0 or 1: none)
    churn: float = 1.5  # temporal cycles per loop where the flipbook's change rolls off


# ---- PNG ---------------------------------------------------------------------------------------------------------


def _chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def png_bytes(pixels: Bytes) -> bytes:
    """Return a PNG of 8-bit pixels shaped (height, width, channels), 1 to 4 channels; no filter, zlib level 9."""
    if pixels.ndim != 3 or pixels.shape[2] not in PNG_COLOUR_TYPES or pixels.dtype != np.uint8:
        msg = f"not 8-bit pixels of 1 to 4 channels: {pixels.shape} {pixels.dtype}"
        raise ValueError(msg)
    height, width, channels = pixels.shape
    rows = np.concatenate([np.zeros((height, 1), np.uint8), pixels.reshape(height, width * channels)], axis=1)
    header = struct.pack(">IIBBBBB", width, height, 8, PNG_COLOUR_TYPES[channels], 0, 0, 0)
    return (
        PNG_SIGNATURE
        + _chunk(b"IHDR", header)
        + _chunk(b"IDAT", zlib.compress(rows.tobytes(), 9))
        + _chunk(b"IEND", b"")
    )


def read_png(data: bytes) -> Bytes:
    """Return the pixels of a PNG this tool wrote (8-bit, no interlace, filter 0 on every row), for the test."""
    if not data.startswith(PNG_SIGNATURE):
        msg = "not a PNG"
        raise ValueError(msg)
    at, header, idat = len(PNG_SIGNATURE), b"", b""
    while at + 8 <= len(data):
        (length,), kind = struct.unpack(">I", data[at : at + 4]), data[at + 4 : at + 8]
        body = data[at + 8 : at + 8 + length]
        header = body if kind == b"IHDR" else header
        idat += body if kind == b"IDAT" else b""
        at += 12 + length
    width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", header)
    channels = {v: k for k, v in PNG_COLOUR_TYPES.items()}[colour]
    if depth != 8 or interlace:
        msg = "only 8-bit, not interlaced"
        raise ValueError(msg)
    rows = np.frombuffer(zlib.decompress(idat), np.uint8).reshape(height, 1 + width * channels)
    if rows[:, 0].any():
        msg = "a row filter other than 0"
        raise ValueError(msg)
    return rows[:, 1:].reshape(height, width, channels).copy()


def write_png(path: Path, pixels: Bytes) -> None:
    """Write pixels as a PNG file."""
    path.write_bytes(png_bytes(pixels))


# ---- noise -------------------------------------------------------------------------------------------------------


def _spatial_frequencies(size: int) -> tuple[Floats, Floats]:
    """Return the whole cycles per tile of each FFT bin, along y (all) and x (half: a real field)."""
    fy = np.fft.fftfreq(size) * size
    fx = np.fft.rfftfreq(size) * size
    return fy.astype(np.float64), fx.astype(np.float64)


LARGEST = 3.0  # cycles per tile under which the spectrum fades: no single wave across the tile (it would show as bands)


def _amplitude(cycles: Floats, detail: float, slope: float) -> Floats:
    """Return a radial spectrum: as 1 / cycles^slope, faded under LARGEST and past `detail`, 0 at 0 (no mean)."""
    safe = np.where(cycles > 0, cycles, 1.0)
    amplitude = safe**-slope * np.exp(-((cycles / detail) ** 2)) * (1 - np.exp(-((cycles / LARGEST) ** 2)))
    return np.asarray(np.where(cycles > 0, amplitude, 0.0), np.float64)


def _standard(field: Floats) -> Floats:
    """Return the field with a mean of 0 and a standard deviation of 1."""
    return np.asarray((field - field.mean()) / (field.std() or 1.0), np.float64)


def periodic_noise(rng: np.random.Generator, size: int, *, detail: float, slope: float = 2.0) -> Floats:
    """Return a tileable, isotropic noise field (size x size), mean 0, deviation 1."""
    fy, fx = _spatial_frequencies(size)
    cycles = np.hypot(fy[:, None], fx[None, :])
    spectrum = (rng.standard_normal(cycles.shape) + 1j * rng.standard_normal(cycles.shape)) * _amplitude(
        cycles, detail, slope
    )
    return _standard(np.fft.irfft2(spectrum, s=(size, size), axes=(0, 1)).astype(np.float64))


def looping_noise(  # noqa: PLR0913 - the spectrum's two shapes, space and time
    rng: np.random.Generator, size: int, frames: int, *, detail: float, churn: float, slope: float = 2.0
) -> Floats:
    """Return `frames` frames of a noise periodic in x, y and time (frames x size x size), mean 0, deviation 1."""
    fy, fx = _spatial_frequencies(size)
    ft = np.fft.fftfreq(frames) * frames
    cycles = np.hypot(fy[None, :, None], fx[None, None, :])
    shape = (frames, size, size // 2 + 1)
    spectrum = (rng.standard_normal(shape) + 1j * rng.standard_normal(shape)) * (
        _amplitude(cycles, detail, slope) * np.exp(-((ft[:, None, None] / churn) ** 2))
    )
    return _standard(np.fft.irfftn(spectrum, s=(frames, size, size), axes=(0, 1, 2)).astype(np.float64))


def sample_wrapped(field: Floats, x: Floats, y: Floats) -> Floats:
    """Return the field at fractional pixel coordinates, bilinear, wrapping at the edges (it stays tileable)."""
    size_y, size_x = field.shape
    x0, y0 = np.floor(x).astype(np.int64), np.floor(y).astype(np.int64)
    tx, ty = x - x0, y - y0
    x0, y0 = x0 % size_x, y0 % size_y
    x1, y1 = (x0 + 1) % size_x, (y0 + 1) % size_y
    top = field[y0, x0] * (1 - tx) + field[y0, x1] * tx
    bottom = field[y1, x0] * (1 - tx) + field[y1, x1] * tx
    return np.asarray(top * (1 - ty) + bottom * ty, np.float64)


def _warped(base: Floats, warp_x: Floats, warp_y: Floats, warp: float) -> Floats:
    size = base.shape[0]
    y, x = np.mgrid[0:size, 0:size].astype(np.float64)
    return sample_wrapped(base, x + warp * size * warp_x, y + warp * size * warp_y)


def _smoothstep(v: Floats) -> Floats:
    v = np.clip(v, 0.0, 1.0)
    return np.asarray(v * v * (3 - 2 * v), np.float64)


def shape_opacity(fields: Floats, coverage: float, softness: float = 1.0) -> Floats:
    """Return the opacity (0 to 1) of noise fields: dense blobs, wide clear gaps, soft edges.

    A soft threshold placed so that `coverage` of the pixels are more than half opaque, over all the fields at once
    (the frames of a flipbook keep the same density).
    """
    middle = float(np.quantile(fields, 1 - coverage))
    soft = float(np.quantile(np.abs(fields - middle), 0.5))  # the edges' width: half the pixels are within it
    return _smoothstep((fields - middle) / (4 * soft * softness) + 0.5)


def mist_opacity(mist: Mist) -> Floats:
    """Return the still mist's opacity, size x size, 0 to 1."""
    rng = np.random.default_rng(mist.seed)
    base = periodic_noise(rng, mist.size, detail=mist.detail)
    wx = periodic_noise(rng, mist.size, detail=mist.detail / 4, slope=2.5)
    wy = periodic_noise(rng, mist.size, detail=mist.detail / 4, slope=2.5)
    wisps = periodic_noise(rng, mist.size, detail=mist.detail * 1.5, slope=1.5)  # a finer layer, at low contrast
    field = _warped(base, wx, wy, mist.warp) + 0.25 * _warped(wisps, wy, wx, mist.warp)
    return shape_opacity(field, mist.coverage, mist.softness)


def flipbook_opacity(mist: Mist) -> Floats:
    """Return the flipbook's opacity, frames x size x size, 0 to 1, looping (the last frame leads into the first)."""
    rng = np.random.default_rng(mist.seed + 1)
    n, size = mist.frames, mist.size
    base = looping_noise(rng, size, n, detail=mist.detail, churn=mist.churn)
    wx = looping_noise(rng, size, n, detail=mist.detail / 4, churn=mist.churn, slope=2.5)
    wy = looping_noise(rng, size, n, detail=mist.detail / 4, churn=mist.churn, slope=2.5)
    wisps = looping_noise(rng, size, n, detail=mist.detail * 1.5, churn=mist.churn * 2, slope=1.5)
    field = np.stack(
        [
            _warped(base[f], wx[f], wy[f], mist.warp) + 0.25 * _warped(wisps[f], wy[f], wx[f], mist.warp)
            for f in range(n)
        ]
    )
    return shape_opacity(field, mist.coverage, mist.softness)


# ---- images ------------------------------------------------------------------------------------------------------


def to_bytes(v: Floats) -> Bytes:
    """Return 0-1 values as 8-bit levels, rounded."""
    return np.asarray(np.clip(np.rint(v * 255), 0, 255), np.uint8)


def encode(opacity: Floats, gamma: float) -> Floats:
    """Return the opacity as stored: v^(1/gamma), so that a texture read as sRGB gives back about v (gamma 1: as is)."""
    return np.asarray(opacity ** (1 / gamma), np.float64)


def rgba(opacity: Floats, colour: tuple[int, int, int], gamma: float) -> Bytes:
    """Return the mist as RGBA: the colour everywhere, the (encoded) opacity in the alpha."""
    out = np.empty((*opacity.shape, 4), np.uint8)
    out[..., :3] = colour
    out[..., 3] = to_bytes(encode(opacity, gamma))
    return out


def grey(opacity: Floats, gamma: float) -> Bytes:
    """Return the (encoded) opacity as grey levels, one channel."""
    return to_bytes(encode(opacity, gamma))[..., None]


def over_dark(opacity: Floats, colour: tuple[int, int, int]) -> Bytes:
    """Return the mist composited over dark grey (RGB), its opacity as the eye will see it."""
    a = opacity[..., None]
    out = np.asarray(colour, np.float64) * a + np.asarray(DARK_GREY, np.float64) * (1 - a)
    return np.asarray(np.rint(out), np.uint8)


def checkerboard(size: int, cells: int = 8) -> Bytes:
    """Return an RGB checkerboard of cells x cells, each numbered from the top left, row by row."""
    cell = size // cells
    y, x = np.mgrid[0:size, 0:size]
    dark = ((x // cell + y // cell) % 2).astype(bool)
    out = np.where(dark[..., None], np.uint8(60), np.uint8(215)).astype(np.uint8).repeat(3, axis=2)
    scale = max(1, cell // 12)
    for row in range(cells):
        for col in range(cells):
            text = str(row * cells + col)
            ink = 255 if (row + col) % 2 else 0
            width = (4 * len(text) - 1) * scale
            left, top = col * cell + (cell - width) // 2, row * cell + (cell - 5 * scale) // 2
            for i, ch in enumerate(text):
                glyph = np.array([int(c) for c in DIGITS[int(ch)]], bool).reshape(5, 3)
                block = np.kron(glyph, np.ones((scale, scale), bool))
                gx = left + 4 * scale * i
                region = out[top : top + 5 * scale, gx : gx + 3 * scale]
                region[block[: region.shape[0], : region.shape[1]]] = ink
    return out


def uv_gradient(size: int) -> Bytes:
    """Return RGB: R = U (left 0 to right 255), G = V (top 0 to bottom 255), B = 0."""
    ramp = np.rint(np.arange(size) * 255 / (size - 1)).astype(np.uint8)
    out = np.zeros((size, size, 3), np.uint8)
    out[..., 0] = ramp[None, :]
    out[..., 1] = ramp[:, None]
    return out


def grid(images: list[Bytes], columns: int = 4) -> Bytes:
    """Return the images in rows of `columns`, left to right then top to bottom (a short last row padded black)."""
    blank = np.zeros_like(images[0])
    padded = images + [blank] * (-len(images) % columns)
    rows = [np.concatenate(padded[i : i + columns], axis=1) for i in range(0, len(padded), columns)]
    return np.asarray(np.concatenate(rows, axis=0), np.uint8)


def tiled(image: Bytes, times: int = 2) -> Bytes:
    """Return the image repeated times x times."""
    return np.asarray(np.tile(image, (times, times, 1)), np.uint8)


# ---- command line ------------------------------------------------------------------------------------------------


def colour_of(text: str) -> tuple[int, int, int]:
    """Return an RGB colour from hex text ('0B0A10' or '#0B0A10')."""
    digits = text[1:] if text.startswith("#") else text
    if len(digits) != 6 or any(c not in "0123456789abcdefABCDEF" for c in digits):
        msg = f"not a colour such as 0B0A10: {text}"
        raise argparse.ArgumentTypeError(msg)
    return int(digits[0:2], 16), int(digits[2:4], 16), int(digits[4:6], 16)


def write_all(out: Path, mist: Mist, colour: tuple[int, int, int], gamma: float) -> list[Path]:
    """Write every output into `out`; return their paths."""
    out.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []

    def put(name: str, pixels: Bytes) -> None:
        write_png(out / name, pixels)
        written.append(out / name)

    put("Zanzo_test_checker.png", checkerboard(mist.size))
    put("Zanzo_test_uv.png", uv_gradient(mist.size))
    still = mist_opacity(mist)
    put("Zanzo_mist.png", rgba(still, colour, gamma))
    put("Zanzo_mist_grey.png", grey(still, gamma))
    put("Zanzo_mist_preview.png", tiled(over_dark(still, colour)))
    if mist.frames > 1:
        frames = flipbook_opacity(mist)
        for f in range(mist.frames):
            put(f"Zanzo_mist_flip_{f:02d}.png", rgba(frames[f], colour, gamma))
        put("Zanzo_mist_flip_preview.png", grid([over_dark(f, colour) for f in frames]))
    return written


def main(argv: list[str] | None = None) -> int:
    """Parse the arguments, write the textures, say where."""
    d = Mist()
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--out", type=Path, default=Path("mist"), help="output folder (default: mist)")
    p.add_argument("--size", type=int, default=d.size, help="pixels a side, a power of 2 (default 512)")
    p.add_argument("--seed", type=int, default=d.seed, help="another seed, another mist (default 7)")
    p.add_argument("--frames", type=int, default=d.frames, help="flipbook frames, 0 = none (default 16)")
    p.add_argument("--detail", type=float, default=d.detail, help="finest cycles per tile (default 20)")
    p.add_argument("--warp", type=float, default=d.warp, help="swirl, in tiles (default 0.05)")
    p.add_argument("--coverage", type=float, default=d.coverage, help="share of mist, 0.1 to 0.9 (default 0.5)")
    p.add_argument("--softness", type=float, default=d.softness, help="edge width, 0.3 to 4 (default 1.3)")
    p.add_argument("--churn", type=float, default=d.churn, help="flipbook change per loop (default 1.5)")
    p.add_argument("--gamma", type=float, default=2.2, help="opacity stored as v^(1/gamma); 1 = linear (default 2.2)")
    p.add_argument("--color", type=colour_of, default=(0x0B, 0x0A, 0x10), help="mist colour (default 0B0A10)")
    a = p.parse_args(argv)
    if a.size < 16 or a.size > 4096 or a.size & (a.size - 1):
        p.error("--size: a power of 2 from 16 to 4096")
    if (
        not 0.1 <= a.coverage <= 0.9
        or not 0 < a.detail <= a.size / 2
        or not 0.3 <= a.softness <= 4
        or a.gamma <= 0
        or not 0 <= a.frames <= 64
        or a.churn <= 0
    ):
        p.error(
            "--coverage 0.1 to 0.9, --detail above 0 up to size / 2, --softness 0.3 to 4, --gamma above 0, "
            "--frames 0 to 64, --churn above 0"
        )
    mist = Mist(a.size, a.seed, a.detail, a.warp, a.coverage, a.softness, a.frames, a.churn)
    for path in write_all(a.out, mist, a.color, a.gamma):
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
