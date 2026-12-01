#!/usr/bin/env python
"""Generate every icon/artwork asset the Microsoft Store submission needs.

Run with any Python 3 that has Pillow installed:

    python store/make-assets.py

Outputs:
  native/assets/strfind.ico         multi-size icon compiled into the exe
  store/assets/*.png               MSIX package logos + target-size variants
  store/listing/AppTile_300x300.png  Store listing 1:1 tile
  store/listing/Hero_1920x1080.png   Store listing 16:9 hero (no text, no UI)

Design: dark-green rounded square, white magnifier, warm-yellow "match"
capsule inside the lens.  Everything is drawn from primitives so the artwork
is original and reproducible.
"""

from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
NATIVE_ASSETS = ROOT / "native" / "assets"
STORE_ASSETS = ROOT / "store" / "assets"
LISTING = ROOT / "store" / "listing"

# Palette mirrors native/src/sf_gui_internal.h (accent + match highlight).
BG_TOP = (20, 61, 34)       # deep forest
BG_BOTTOM = (26, 127, 55)   # accent green #1A7F37
YELLOW = (255, 224, 138)    # #FFE08A, the in-app match highlight
WHITE = (255, 255, 255)
INK = (15, 38, 23)


def _rounded_mask(size: int, radius: float) -> Image.Image:
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        (0, 0, size - 1, size - 1), radius=radius, fill=255
    )
    return mask


def _vertical_gradient(size: int, top: tuple[int, int, int], bottom: tuple[int, int, int]) -> Image.Image:
    img = Image.new("RGB", (size, size))
    px = img.load()
    for y in range(size):
        t = y / max(1, size - 1)
        # ease-in so the deep tone dominates the upper half
        t = t * t * (3 - 2 * t)
        px_row = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        for x in range(size):
            px[x, y] = px_row
    return img


def _draw_magnifier(
    draw: ImageDraw.ImageDraw,
    size: int,
    cx: float,
    cy: float,
    r: float,
    ring: tuple[int, int, int, int],
    lens: tuple[int, int, int, int] | None,
    highlight: tuple[int, int, int, int] | None,
    handle: tuple[int, int, int, int] | None,
    handle_angle: float = -45.0,
    handle_len: float = 0.30,
    ring_w: float | None = None,
) -> None:
    """Draw a magnifier at (cx, cy) with lens radius r (all coordinates are pixels)."""
    ring_w = ring_w or r * 0.18
    # handle first, so the ring overlaps its root cleanly
    if handle is not None:
        a = math.radians(handle_angle)
        x0 = cx + math.cos(a) * (r * 0.92)
        y0 = cy + math.sin(a) * (r * 0.92)
        x1 = cx + math.cos(a) * (r + size * handle_len)
        y1 = cy + math.sin(a) * (r + size * handle_len)
        draw.line([(x0, y0), (x1, y1)], fill=handle, width=max(2, int(ring_w * 1.55)))
        cap = max(2, int(ring_w * 0.78))
        for x, y in ((x0, y0), (x1, y1)):
            draw.ellipse((x - cap, y - cap, x + cap, y + cap), fill=handle)
    if lens is not None:
        draw.ellipse((cx - r, cy - r, cx + r, cy + r), fill=lens)
    if highlight is not None:
        # short horizontal "matched substring" capsule inside the lens
        bw = r * 0.95
        bh = r * 0.26
        draw.rounded_rectangle(
            (cx - bw / 2, cy - bh / 2, cx + bw / 2, cy + bh / 2),
            radius=bh / 2,
            fill=highlight,
        )
    if ring is not None:
        draw.ellipse(
            (cx - r, cy - r, cx + r, cy + r), outline=ring, width=max(2, int(ring_w))
        )


def render_master(size: int = 2048, plate: bool = True) -> Image.Image:
    """Render the app icon at `size`; `plate=False` gives the transparent taskbar variant."""
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    if plate:
        grad = _vertical_gradient(size, BG_TOP, BG_BOTTOM).convert("RGBA")
        # soft top-left sheen
        sheen = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        sd = ImageDraw.Draw(sheen)
        sd.ellipse(
            (-size * 0.45, -size * 0.55, size * 0.85, size * 0.65),
            fill=(255, 255, 255, 20),
        )
        sheen = sheen.filter(ImageFilter.GaussianBlur(size * 0.06))
        grad.alpha_composite(sheen)
        mask = _rounded_mask(size, size * 0.22)
        img.paste(grad, (0, 0), mask)

        ring = (255, 255, 255, 255)
        lens = (255, 255, 255, 235)
        highlight = YELLOW + (255,)
        handle = (255, 255, 255, 255)
    else:
        ring = (16, 84, 42, 255) if size else None
        lens = (255, 255, 255, 250)
        highlight = YELLOW + (255,)
        handle = (16, 84, 42, 255)

    # drop shadow behind the glyph
    shadow = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    _draw_magnifier(
        sd,
        size,
        size * 0.44,
        size * 0.44,
        size * 0.23,
        ring=None,
        lens=(0, 0, 0, 90),
        highlight=None,
        handle=(0, 0, 0, 90),
        handle_len=0.22,
    )
    shadow = shadow.filter(ImageFilter.GaussianBlur(size * 0.018))
    img.alpha_composite(shadow)
    shadow.close()

    glyph = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glyph)
    _draw_magnifier(
        gd,
        size,
        size * 0.44,
        size * 0.44,
        size * 0.23,
        ring=ring,
        lens=lens,
        highlight=highlight,
        handle=handle,
        handle_len=0.22,
        ring_w=size * 0.042,
    )
    img.alpha_composite(glyph)
    return img


def resize(img: Image.Image, w: int, h: int) -> Image.Image:
    return img.resize((w, h), Image.LANCZOS)


def save_png(img: Image.Image, path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    img.save(path, "PNG", optimize=True)


def make_package_assets() -> None:
    master = render_master(2048, plate=True)
    unplated = render_master(1024, plate=False)
    lightunplated = render_master(1024, plate=False)
    # light-unplated is a white-on-transparent glyph for dark taskbars
    px = lightunplated.load()
    for y in range(lightunplated.height):
        for x in range(lightunplated.width):
            r, g, b, a = px[x, y]
            if a and (g < 140 or r < 140):
                px[x, y] = (255, 255, 255, a)

    STORE_ASSETS.mkdir(parents=True, exist_ok=True)
    save_png(master, STORE_ASSETS / "master-2048.png")

    # --- StoreLogo (manifest "Logo" is a 50x50 image; no larger variants)
    save_png(resize(master, 50, 50), STORE_ASSETS / "StoreLogo.png")

    # --- Square44x44Logo
    for size in (22, 24, 32, 44, 48, 64, 88, 176, 264, 256):
        save_png(resize(master, size, size), STORE_ASSETS / f"Square44x44Logo.targetsize-{size}.png")
    save_png(resize(master, 44, 44), STORE_ASSETS / "Square44x44Logo.png")
    for size in (44, 48):
        save_png(
            resize(unplated, size, size),
            STORE_ASSETS / f"Square44x44Logo.targetsize-{size}_altform-unplated.png",
        )
        save_png(
            resize(lightunplated, size, size),
            STORE_ASSETS / f"Square44x44Logo.targetsize-{size}_altform-lightunplated.png",
        )

    # --- Square150x150Logo
    for size in (100, 150, 200, 300, 450, 600):
        save_png(resize(master, size, size), STORE_ASSETS / f"Square150x150Logo.targetsize-{size}.png")
    save_png(resize(master, 150, 150), STORE_ASSETS / "Square150x150Logo.png")

    # --- Wide310x150Logo: only the 310x150 base.  WACK misreads targetsize-* variants
    #     of a wide tile as square images and fails "image exceeds size limit".
    w, h = 310, 150
    wide = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    wd = ImageDraw.Draw(wide)
    grad = _vertical_gradient(h, BG_TOP, BG_BOTTOM).convert("RGBA")
    grad = grad.resize((w, h), Image.BILINEAR)
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), radius=h * 0.22, fill=255)
    wide.paste(grad, (0, 0), mask)
    wide.alpha_composite(resize(master, h, h), ((w - h) // 2, 0))
    save_png(wide, STORE_ASSETS / "Wide310x150Logo.png")

    # --- Square310x310Logo
    for size in (310, 465, 620):
        save_png(resize(master, size, size), STORE_ASSETS / f"Square310x310Logo.targetsize-{size}.png")
    save_png(resize(master, 310, 310), STORE_ASSETS / "Square310x310Logo.png")

    # --- Square71x71Logo (small tile)
    for size in (71, 142, 213):
        save_png(resize(master, size, size), STORE_ASSETS / f"Square71x71Logo.targetsize-{size}.png")
    save_png(resize(master, 71, 71), STORE_ASSETS / "Square71x71Logo.png")

    # --- application icon for explorer/exe
    NATIVE_ASSETS.mkdir(parents=True, exist_ok=True)
    ico = resize(master, 256, 256)
    ico.save(NATIVE_ASSETS / "strfind.ico", sizes=[(16, 16), (20, 20), (24, 24), (32, 32),
                                                   (40, 40), (48, 48), (64, 64), (128, 128),
                                                   (256, 256)])


def make_listing_art() -> None:
    LISTING.mkdir(parents=True, exist_ok=True)
    master = render_master(2048, plate=True)
    save_png(resize(master, 300, 300), LISTING / "AppTile_300x300.png")

    # 16:9 hero: a wide magnification scene over abstract code lines.  No text,
    # no app UI, no device imagery, per Store guidance.
    W, H = 1920, 1080
    hero = Image.new("RGB", (W, H), (10, 22, 15))
    d = ImageDraw.Draw(hero)
    for y in range(H):
        t = y / (H - 1)
        c = (
            int(10 + 6 * t),
            int(22 + 40 * t),
            int(15 + 20 * t),
        )
        d.line([(0, y), (W, y)], fill=c)

    # glow behind the lens
    glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse((760, 200, 1300, 740), fill=(40, 180, 90, 70))
    glow = glow.filter(ImageFilter.GaussianBlur(90))
    hero = Image.alpha_composite(hero.convert("RGBA"), glow)
    d = ImageDraw.Draw(hero)

    # abstract code lines left/right, receding
    import random

    random.seed(7)
    for i in range(18):
        y = 120 + i * 48
        maxw = 380 - (i % 6) * 34
        for half in (0, 1):
            x0 = 80 if half == 0 else W - 80 - maxw
            segs = random.randint(2, 4)
            x = x0
            for _ in range(segs):
                w = random.randint(20, max(24, maxw // segs))
                col = (70, 120, 92, 110) if (i + segs) % 3 else (90, 160, 110, 130)
                d.rounded_rectangle((x, y, x + w, y + 12), radius=6, fill=col)
                x += w + random.randint(10, 26)
                if x > (x0 + maxw):
                    break

    # big magnifier
    _draw_magnifier(
        d,
        W,
        W * 0.52,
        H * 0.46,
        230,
        ring=(255, 255, 255, 255),
        lens=(235, 248, 238, 235),
        highlight=YELLOW + (255,),
        handle=(255, 255, 255, 255),
        handle_len=0.19,
        ring_w=42,
    )
    # match rays
    for ang in (-150, -120, -60, -30):
        a = math.radians(ang)
        x0 = W * 0.52 + math.cos(a) * 300
        y0 = H * 0.46 + math.sin(a) * 300
        x1 = W * 0.52 + math.cos(a) * 380
        y1 = H * 0.46 + math.sin(a) * 380
        d.line([(x0, y0), (x1, y1)], fill=(255, 224, 138, 70), width=6)

    # vignette
    vig = Image.new("L", (W, H), 0)
    vd = ImageDraw.Draw(vig)
    vd.ellipse((-W * 0.15, -H * 0.25, W * 1.15, H * 1.25), fill=255)
    vig = vig.filter(ImageFilter.GaussianBlur(120))
    black = Image.new("RGBA", (W, H), (0, 0, 0, 255))
    hero = Image.composite(hero, black, vig)
    save_png(hero.convert("RGB"), LISTING / "Hero_1920x1080.png")


def main() -> None:
    make_package_assets()
    make_listing_art()
    print("assets written:")
    for folder in (STORE_ASSETS, LISTING, NATIVE_ASSETS):
        count = len(list(folder.glob("*.png"))) + len(list(folder.glob("*.ico")))
        print(f"  {folder.relative_to(ROOT)}: {count} files")


if __name__ == "__main__":
    main()
