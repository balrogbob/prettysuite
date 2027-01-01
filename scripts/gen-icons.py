#!/usr/bin/env python3
"""Generate Pretty Suite PNG and ICO brand-tile icons.

The tile style mirrors shared/prettyui/src/pui.c (rounded orange gradient tile,
white bold two-letter glyph) and the glyphs mirror prettyhub's catalog, with
'pb' for prettybox and 'ph' for prettyhub. Requires Pillow and a bold sans font
(Segoe UI Bold on Windows by default).

Usage: python scripts/gen-icons.py [--out icons] [--font C:/Windows/Fonts/segoeuib.ttf]
"""
import argparse
import os
import sys

try:
    from PIL import Image, ImageDraw, ImageFilter, ImageFont
except ImportError as exc:  # pragma: no cover
    print("gen-icons.py: Pillow is required (pip install Pillow)", file=sys.stderr)
    raise SystemExit(1) from exc

APPS = [
    ("mdpretty", "md"), ("editpretty", "ed"), ("shrinkpretty", "sh"),
    ("paintpretty", "pa"), ("filepretty", "fi"), ("diffpretty", "di"),
    ("hexpretty", "hx"), ("searchpretty", "se"), ("dupretty", "du"),
    ("tablepretty", "tb"), ("checksumpretty", "ck"), ("logpretty", "lg"),
    ("toppretty", "tp"), ("sedpretty", "sd"), ("jsonpretty", "jp"),
    ("datepretty", "dt"), ("bcpretty", "bc"), ("netpretty", "np"),
    ("docpretty", "dp"), ("slidepretty", "sp"), ("prettyhub", "ph"),
    ("prettybox", "pb"),
]

# Colors from pui.c brand tile drawing (light theme gradient).
TOP = (0xE0, 0x6A, 0x3E)
BOTTOM = (0xC3, 0x4A, 0x26)


def render_tile(glyph: str, font_path: str) -> Image.Image:
    high = 1024
    margin = 40
    radius = 272
    # vertical gradient
    grad = Image.new("RGB", (1, high))
    gp = grad.load()
    for y in range(high):
        t = y / (high - 1)
        gp[0, y] = tuple(round(TOP[i] * (1 - t) + BOTTOM[i] * t) for i in range(3))
    grad = grad.resize((high, high), Image.Resampling.BILINEAR).convert("RGBA")
    mask = Image.new("L", (high, high), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle((margin, margin, high - margin - 1, high - margin - 1), radius=radius, fill=255)
    tile = Image.new("RGBA", (high, high), (0, 0, 0, 0))
    tile.paste(grad, (0, 0), mask)
    # subtle top gloss line, blurred a little
    gloss = Image.new("RGBA", (high, high), (0, 0, 0, 0))
    gd = ImageDraw.Draw(gloss)
    gd.rounded_rectangle((margin + 64, margin + 36, high - margin - 65, margin + 62), radius=13,
                         fill=(255, 255, 255, 46))
    gloss = gloss.filter(ImageFilter.GaussianBlur(3))
    tile = Image.alpha_composite(tile, Image.composite(gloss, Image.new("RGBA", gloss.size, (0, 0, 0, 0)), mask))
    # glyph centered by its actual ink box
    font = ImageFont.truetype(font_path, 430)
    ink = Image.new("RGBA", (high, high), (0, 0, 0, 0))
    idraw = ImageDraw.Draw(ink)
    box = idraw.textbbox((0, 0), glyph, font=font)
    gw, gh = box[2] - box[0], box[3] - box[1]
    x = (high - gw) / 2 - box[0]
    y = (high - gh) / 2 - box[1] - 8
    # soft glyph shadow
    shadow = Image.new("RGBA", (high, high), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    sd.text((x + 4, y + 15), glyph, font=font, fill=(70, 20, 8, 80))
    shadow = shadow.filter(ImageFilter.GaussianBlur(8))
    ink = Image.composite(shadow, ink, Image.new("L", (high, high), 255))
    tile = Image.alpha_composite(tile, ink)
    ink2 = Image.new("RGBA", (high, high), (0, 0, 0, 0))
    ImageDraw.Draw(ink2).text((x, y), glyph, font=font, fill=(255, 255, 255, 252))
    tile = Image.alpha_composite(tile, ink2)
    # rounded-square drop shadow behind the tile
    shadow_tile = Image.new("RGBA", (high, high), (0, 0, 0, 0))
    std = ImageDraw.Draw(shadow_tile)
    std.rounded_rectangle((margin + 8, margin + 26, high - margin - 8, high - margin + 26),
                          radius=radius, fill=(70, 35, 20, 64))
    shadow_tile = shadow_tile.filter(ImageFilter.GaussianBlur(24))
    out = Image.alpha_composite(shadow_tile, tile)
    return out.resize((256, 256), Image.Resampling.LANCZOS)


def find_font(preferred: str | None) -> str:
    candidates = []
    if preferred:
        candidates.append(preferred)
    env = os.environ.get("PRETTY_ICON_FONT")
    if env:
        candidates.append(env)
    candidates += [
        r"C:\Windows\Fonts\segoeuib.ttf",
        r"C:\Windows\Fonts\arialbd.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    ]
    for c in candidates:
        if c and os.path.isfile(c):
            return c
    raise SystemExit("gen-icons.py: no bold font found; pass --font or set PRETTY_ICON_FONT")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "icons"))
    ap.add_argument("--font", default=None)
    args = ap.parse_args()
    font_path = find_font(args.font)
    os.makedirs(args.out, exist_ok=True)
    for app, glyph in APPS:
        img = render_tile(glyph, font_path)
        png = os.path.join(args.out, app + ".png")
        ico = os.path.join(args.out, app + ".ico")
        img.save(png, "PNG", optimize=True)
        img.save(ico, format="ICO", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
        print(f"{app}: {glyph} -> {png} ({os.path.getsize(png)} bytes), {ico} ({os.path.getsize(ico)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
