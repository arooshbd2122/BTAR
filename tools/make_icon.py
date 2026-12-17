"""Generates resources/app.ico and the dynamic tray icon variants.

A square, monochrome app tile: rounded Graphite-to-Carbon gradient with a
centred Pearl White Bluetooth rune. Every size is rendered from scratch at a
high supersample factor and then packed as its own PNG entry, so the 16px and
20px tray/taskbar variants stay crisp instead of being one blurry downscale.

The tray icons add a small status badge in the lower-right corner:
  idle       hollow ring
  connecting rotating arc
  active     filled dot
  muted      pause bars (with a dimmed rune)
"""

from __future__ import annotations

import io
import math
import struct
from pathlib import Path

from PIL import Image, ImageDraw

SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]

TOP = (0x38, 0x38, 0x38)      # Graphite
BOTTOM = (0x12, 0x12, 0x12)   # just under Carbon
INK = (0xF2, 0xF2, 0xF2, 255) # Pearl White
INK_DIM = (0xA8, 0xA8, 0xA8, 255)
BADGE_BG = (0x12, 0x12, 0x12, 255)
BORDER = (0x55, 0x55, 0x55, 86)  # Slate Grey at low alpha
CORNER = 0.22                 # corner radius as a fraction of the side
STROKE = 0.088                # rune stroke as a fraction of the side

# Rune geometry in a 0..100 square. All three strokes meet at the centre and
# the two diagonals are symmetric under a 180 degree rotation.
STEM = [(50, 14), (50, 86)]
UPPER = [(50, 14), (80, 32), (20, 68)]
LOWER = [(50, 86), (80, 68), (20, 32)]
PATHS = (UPPER, LOWER, STEM)

# Status badge geometry in the same 0..100 coordinate space.
BADGE_C = (75.5, 75.5)
BADGE_R = 17.0


def _supersample(size: int) -> int:
    if size <= 32:
        return 8
    if size <= 64:
        return 6
    return 4


def _gradient(side: int) -> Image.Image:
    column = Image.new("RGB", (1, side))
    for y in range(side):
        t = y / (side - 1) if side > 1 else 0.0
        column.putpixel(
            (0, y),
            tuple(round(TOP[i] + (BOTTOM[i] - TOP[i]) * t) for i in range(3)),
        )
    return column.resize((side, side), Image.Resampling.BICUBIC)


def _draw_badge(draw: ImageDraw.ImageDraw, side: int, status: str) -> None:
    k = side / 100.0
    cx, cy = BADGE_C[0] * k, BADGE_C[1] * k
    outer = BADGE_R * k
    draw.ellipse([cx - outer, cy - outer, cx + outer, cy + outer], fill=BADGE_BG)

    white = INK
    ring = max(1, round(outer * 0.19))
    glyph_r = outer * 0.62

    if status == "idle":
        draw.ellipse(
            [cx - glyph_r, cy - glyph_r, cx + glyph_r, cy + glyph_r],
            outline=white,
            width=ring,
        )
    elif status == "connecting":
        # A 270-degree arc with round caps.
        pad = ring / 2.0
        draw.arc(
            [cx - glyph_r, cy - glyph_r, cx + glyph_r, cy + glyph_r],
            start=35,
            end=305,
            fill=white,
            width=ring,
        )
        for angle in (35, 305):
            a = math.radians(angle)
            ex = cx + math.cos(a) * glyph_r
            ey = cy + math.sin(a) * glyph_r
            draw.ellipse([ex - pad, ey - pad, ex + pad, ey + pad], fill=white)
    elif status == "active":
        dot = glyph_r * 0.82
        draw.ellipse([cx - dot, cy - dot, cx + dot, cy + dot], fill=white)
    elif status == "muted":
        bar_w = max(1, round(outer * 0.30))
        bar_h = outer * 0.76
        gap = outer * 0.22
        for direction in (-1, 1):
            bx = cx + direction * (gap / 2.0 + bar_w / 2.0)
            draw.rounded_rectangle(
                [bx - bar_w / 2.0, cy - bar_h / 2.0, bx + bar_w / 2.0, cy + bar_h / 2.0],
                radius=bar_w * 0.35,
                fill=white,
            )


def render(size: int, status: str | None = None) -> Image.Image:
    if size < 1:
        raise ValueError("icon size must be positive")

    scale = _supersample(size)
    side = size * scale
    icon = Image.new("RGBA", (side, side), (0, 0, 0, 0))

    # Rounded tile filled with the vertical gradient.
    mask = Image.new("L", (side, side), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        [0, 0, side - 1, side - 1],
        radius=round(side * CORNER),
        fill=255,
    )
    icon.paste(_gradient(side), (0, 0), mask)

    draw = ImageDraw.Draw(icon)

    # Hairline inner edge keeps the tile readable on a dark taskbar.
    inset = max(1, round(side * 0.012))
    draw.rounded_rectangle(
        [inset, inset, side - 1 - inset, side - 1 - inset],
        radius=round(side * CORNER * 0.9),
        outline=BORDER,
        width=max(1, round(side * 0.004)),
    )

    k = side / 100.0
    stroke = max(1, round(side * STROKE))
    radius = stroke / 2.0
    ink = INK_DIM if status == "muted" else INK

    def point(x: float, y: float) -> tuple[float, float]:
        return (x * k, y * k)

    for path in PATHS:
        points = [point(x, y) for x, y in path]
        draw.line(points, fill=ink, width=stroke, joint="curve")
        # Round caps and vertices; PIL's line joints are not always round.
        for x, y in points:
            draw.ellipse([x - radius, y - radius, x + radius, y + radius], fill=ink)

    if status:
        _draw_badge(draw, side, status)

    return icon.resize((size, size), Image.Resampling.LANCZOS)


def _pack_ico(dest: Path, status: str | None) -> None:
    blobs: list[bytes] = []
    for size in SIZES:
        buffer = io.BytesIO()
        render(size, status).save(buffer, format="PNG", optimize=True)
        blobs.append(buffer.getvalue())

    header = struct.pack("<HHH", 0, 1, len(SIZES))
    offset = 6 + 16 * len(SIZES)
    entries = bytearray()
    for size, blob in zip(SIZES, blobs):
        dimension = 0 if size >= 256 else size
        entries += struct.pack(
            "<BBBBHHII",
            dimension,  # width
            dimension,  # height
            0,          # palette colours
            0,          # reserved
            1,          # colour planes
            32,         # bits per pixel
            len(blob),
            offset,
        )
        offset += len(blob)

    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(header + bytes(entries) + b"".join(blobs))


def build_ico(dest: Path) -> None:
    _pack_ico(dest, None)


def build_tray_icons(folder: Path) -> None:
    for status in ("idle", "connecting", "active", "muted"):
        _pack_ico(folder / f"tray-{status}.ico", status)


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    resources = root / "resources"
    build_ico(resources / "app.ico")
    build_tray_icons(resources)
    print(f"wrote app.ico and tray icons ({', '.join(str(s) for s in SIZES)})")


if __name__ == "__main__":
    main()
