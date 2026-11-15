#!/usr/bin/env python3
"""Draw the WUHB icon and splash screens into packaging/.

    tools/make_packaging_art.py [version-badge]

AlphaSwitch ships no Mojang content, so its HOME Menu art is drawn here from
nothing: a flat isometric cube (pixel art: its blocks are 2-4 px square) and the
project's name. Run by hand when the art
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


def cube(img: Image.Image, cx: float, cy: float, s: float, k: int) -> None:
    """A pixel-art isometric cube of edge `s`, centred on (cx, cy), built from
    `k` x `k` pixel blocks.

    Classic 2:1 pixel isometry: the top face's edges step one row per two
    columns. The sprite is decided by integer column/row arithmetic on a grid
    `k` times coarser than `img`, then enlarged by exactly `k` with
    nearest-neighbour, so every art pixel is the same size and the edges are
    clean staircases. Same overall size as the polygon cube it replaces.
    """
    n = max(2, round(0.866 * s / k))      # half the sprite's width, in art pixels
    h = max(2, round(2 * s / k) - n)      # vertical edge: total height matches 2s
    sprite = Image.new("RGBA", (2 * n, n + h))
    px = sprite.load()
    for x in range(2 * n):
        m = min(x, 2 * n - 1 - x) // 2
        t0, t1 = n // 2 - 1 - m, n // 2 + 1 + m
        for y in range(t0, t1):
            px[x, y] = FACE_TOP + (255,)
        for y in range(t1, t1 + h):
            if y < n + h:
                px[x, y] = (FACE_LEFT if x < n else FACE_RIGHT) + (255,)
    big = sprite.resize((sprite.width * k, sprite.height * k), Image.NEAREST)
    img.paste(big, (round(cx - big.width / 2), round(cy - s)), big)


def centred_text(draw, y, text, f, fill, w):
    box = draw.textbbox((0, 0), text, font=f)
    draw.text(((w - (box[2] - box[0])) / 2 - box[0], y), text, font=f, fill=fill)


def icon(badge: str) -> Image.Image:
    img = background(128, 128)
    d = ImageDraw.Draw(img)
    cube(img, 64, 62, 34, 2)
    centred_text(d, 98, badge, font(18), TEXT, 128)
    return img


def splash(w: int, h: int, badge: str) -> Image.Image:
    img = background(w, h)
    d = ImageDraw.Draw(img)
    unit = h / 720
    cube(img, w / 2, h * 0.44, 120 * unit, round(w / 320))
    centred_text(d, h * 0.64, "AlphaSwitch", font(round(84 * unit)), TEXT, w)
    centred_text(d, h * 0.64 + 104 * unit, badge, font(round(36 * unit)), MUTED, w)
    return img


def main() -> None:
    badge = sys.argv[1] if len(sys.argv) > 1 else "a1.1.2"
    OUT.mkdir(exist_ok=True)
    art = icon(badge)
    art.save(OUT / "icon.png")
    # The 256x256 the NSP/NRO carry: the same art at 2x nearest-neighbour.
    art.resize((256, 256), Image.NEAREST).save(OUT / "icon.jpg", quality=100, subsampling=0)
    splash(1280, 720, badge).save(OUT / "tv-splash.png")
    splash(854, 480, badge).save(OUT / "drc-splash.png")
    print(f"wrote {OUT}/icon.png, tv-splash.png, drc-splash.png")


if __name__ == "__main__":
    main()
