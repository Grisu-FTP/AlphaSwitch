#!/usr/bin/env python3
"""Draw the WUHB icon and splash screens into packaging/.

    tools/make_packaging_art.py [version-badge]

AlphaSwitch ships no Mojang content, so its HOME Menu art is drawn here from
nothing: a flat isometric cube and the project's name. Run by hand when the art
should change; the PNGs it writes are checked in, and the build only reads them.

Sizes are what wuhbtool expects: a 128x128 icon, a 1280x720 TV splash and an
854x480 GamePad splash.
"""

import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

REPO = Path(__file__).resolve().parent.parent
OUT = REPO / "packaging"

BG_TOP = (18, 32, 44)
BG_BOTTOM = (8, 14, 20)
FACE_TOP = (86, 196, 186)
FACE_LEFT = (40, 128, 124)
FACE_RIGHT = (26, 92, 96)
TEXT = (232, 240, 238)
MUTED = (140, 170, 168)


def font(size: int) -> ImageFont.ImageFont:
    for name in ("DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                 "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def background(w: int, h: int) -> Image.Image:
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = tuple(round(a + (b - a) * t) for a, b in zip(BG_TOP, BG_BOTTOM))
        for x in range(w):
            px[x, y] = c
    return img


def cube(draw: ImageDraw.ImageDraw, cx: float, cy: float, s: float) -> None:
    """An isometric cube of edge `s`, centred on (cx, cy)."""
    dx, dy = s * 0.866, s * 0.5
    top = (cx, cy - s)
    left = (cx - dx, cy - s + dy)
    right = (cx + dx, cy - s + dy)
    mid = (cx, cy - s + 2 * dy)
    left_b = (left[0], left[1] + s)
    right_b = (right[0], right[1] + s)
    mid_b = (mid[0], mid[1] + s)
    draw.polygon([top, right, mid, left], fill=FACE_TOP)
    draw.polygon([left, mid, mid_b, left_b], fill=FACE_LEFT)
    draw.polygon([mid, right, right_b, mid_b], fill=FACE_RIGHT)


def centred_text(draw, y, text, f, fill, w):
    box = draw.textbbox((0, 0), text, font=f)
    draw.text(((w - (box[2] - box[0])) / 2 - box[0], y), text, font=f, fill=fill)


def icon(badge: str) -> Image.Image:
    img = background(128, 128)
    d = ImageDraw.Draw(img)
    cube(d, 64, 62, 34)
    centred_text(d, 98, badge, font(18), TEXT, 128)
    return img


def splash(w: int, h: int, badge: str) -> Image.Image:
    img = background(w, h)
    d = ImageDraw.Draw(img)
    unit = h / 720
    cube(d, w / 2, h * 0.44, 120 * unit)
    centred_text(d, h * 0.64, "AlphaSwitch", font(round(84 * unit)), TEXT, w)
    centred_text(d, h * 0.64 + 104 * unit, badge, font(round(36 * unit)), MUTED, w)
    return img


def main() -> None:
    badge = sys.argv[1] if len(sys.argv) > 1 else "a1.1.2"
    OUT.mkdir(exist_ok=True)
    icon(badge).save(OUT / "icon.png")
    splash(1280, 720, badge).save(OUT / "tv-splash.png")
    splash(854, 480, badge).save(OUT / "drc-splash.png")
    print(f"wrote {OUT}/icon.png, tv-splash.png, drc-splash.png")


if __name__ == "__main__":
    main()
