# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
"""Generates docs/cover.png, the illustration used by the demo document.
Development-only helper: needs Python 3 with Pillow and numpy.
"""
from PIL import Image, ImageDraw, ImageFilter, ImageFont
import numpy as np
import os

W, H = 1200, 520
S = 2
FONT_DIR = r"C:\Windows\Fonts"
OUT = os.path.join(os.path.dirname(__file__), "..", "docs", "cover.png")

INK = (36, 32, 28, 255)
ACCENT = (199, 82, 43, 255)
ACCENT_LIGHT = (224, 104, 60, 255)
PAPER = (255, 253, 249, 255)
MUTED = (150, 140, 126, 255)


def font(name, size):
    return ImageFont.truetype(os.path.join(FONT_DIR, name), size * S)


def gradient(w, h, top, bottom):
    t = np.linspace(0, 1, h)[:, None, None]
    arr = np.array(top)[None, None, :] * (1 - t) + np.array(bottom)[None, None, :] * t
    arr = np.repeat(arr, w, axis=1)
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGB").convert("RGBA")


def soft_ellipse(canvas, cx, cy, rx, ry, color, alpha, blur):
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=color + (alpha,))
    layer = layer.filter(ImageFilter.GaussianBlur(blur))
    canvas.alpha_composite(layer)


def add_shadow(canvas, shape_mask, x, y, blur, alpha, offset=(0, 18)):
    sh = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    shadow = Image.new("RGBA", shape_mask.size, (60, 40, 24, 0))
    shadow.putalpha(shape_mask.point(lambda a: int(a * alpha)))
    sh.alpha_composite(shadow, (int(x + offset[0]), int(y + offset[1])))
    sh = sh.filter(ImageFilter.GaussianBlur(blur))
    canvas.alpha_composite(sh)


def rounded_mask(w, h, r):
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, w - 1, h - 1), r, fill=255)
    return m


def make_sheet(w, h, bg):
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, w - 1, h - 1), 26 * S, fill=bg)
    # faint edge
    d.rounded_rectangle((0, 0, w - 1, h - 1), 26 * S, outline=(226, 216, 203, 255), width=S)
    return img


def text_tracked(d, x, y, text, fnt, fill, tracking):
    for ch in text:
        d.text((x, y), ch, font=fnt, fill=fill)
        x += d.textlength(ch, font=fnt) + tracking


def main():
    w, h = W * S, H * S
    bg = gradient(w, h, (250, 245, 237), (243, 228, 212))
    # warm glow behind the sun, cool glow low left
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse((int(820 * S), int(-80 * S), int(1310 * S), int(390 * S)), fill=(246, 190, 156, 150))
    gd.ellipse((int(-200 * S), int(320 * S), int(420 * S), int(860 * S)), fill=(214, 227, 223, 120))
    glow = glow.filter(ImageFilter.GaussianBlur(120 * S))
    bg.alpha_composite(glow)

    d = ImageDraw.Draw(bg)
    # decorative rings
    for r, a in ((305, 90), (365, 55)):
        d.ellipse(((1010 - r) * S, (118 - r) * S, (1010 + r) * S, (118 + r) * S),
                  outline=(199, 170, 146, a), width=2 * S)
    # sun
    sun_x, sun_y, sun_r = 1012 * S, 120 * S, 96 * S
    soft_ellipse(bg, sun_x, sun_y + 10 * S, sun_r * 0.95, sun_r * 0.95, (150, 70, 35), 110, 26 * S)
    d = ImageDraw.Draw(bg)
    d.ellipse((sun_x - sun_r, sun_y - sun_r, sun_x + sun_r, sun_y + sun_r), fill=ACCENT)
    d.ellipse((sun_x - sun_r + 16 * S, sun_y - sun_r + 14 * S, sun_x + sun_r - 30 * S, sun_y + sun_r - 34 * S),
              fill=(218, 108, 64, 255))
    d.ellipse((sun_x - 70 * S, sun_y - 68 * S, sun_x + 34 * S, sun_y + 38 * S), fill=(210, 96, 54, 255))

    # ----- back sheet -----
    sw, sh = 330 * S, 392 * S
    back = make_sheet(sw, sh, (247, 240, 230, 255))
    bd = ImageDraw.Draw(back)
    for i, ww in enumerate((210, 250, 180, 230)):
        bd.rounded_rectangle((34 * S, (54 + i * 28) * S, (34 + ww) * S, (64 + i * 28) * S), 5 * S,
                             fill=(214, 203, 188, 255))
    back_m = rounded_mask(sw, sh, 26 * S)
    back_rot = back.rotate(8.5, resample=Image.BICUBIC, expand=True)
    bm_rot = back_m.rotate(8.5, resample=Image.BICUBIC, expand=True)
    bx, by = 250 * S, 70 * S
    add_shadow(bg, bm_rot, bx, by, 26 * S, 62)
    bg.alpha_composite(back_rot, (bx, by))

    # ----- middle sheet -----
    mw, mh = 336 * S, 404 * S
    mid = make_sheet(mw, mh, (251, 245, 237, 255))
    md = ImageDraw.Draw(mid)
    md.rounded_rectangle((30 * S, 36 * S, 118 * S, 46 * S), 5 * S, fill=(224, 104, 60, 255))
    for i, ww in enumerate((236, 190, 262, 150)):
        md.rounded_rectangle((30 * S, (74 + i * 27) * S, (30 + ww) * S, (83 + i * 27) * S), 4 * S,
                             fill=(206, 195, 180, 255))
    md.rounded_rectangle((30 * S, 200 * S, 306 * S, 286 * S), 16 * S, fill=(27, 31, 40, 255))
    for i, (col, ww) in enumerate((((199, 146, 234), 110), ((195, 232, 141), 160), ((130, 170, 255), 88))):
        md.rounded_rectangle((48 * S, (220 + i * 18) * S, (48 + ww) * S, (227 + i * 18) * S), 3 * S, fill=col + (255,))
    md.rounded_rectangle((30 * S, 312 * S, 250 * S, 321 * S), 4 * S, fill=(206, 195, 180, 255))
    mid_m = rounded_mask(mw, mh, 26 * S)
    mid_rot = mid.rotate(-6.2, resample=Image.BICUBIC, expand=True)
    mm_rot = mid_m.rotate(-6.2, resample=Image.BICUBIC, expand=True)
    mx, my = 360 * S, 54 * S
    add_shadow(bg, mm_rot, mx, my, 28 * S, 72)
    bg.alpha_composite(mid_rot, (mx, my))

    # ----- main sheet -----
    fw, fh = 382 * S, 420 * S
    front = make_sheet(fw, fh, PAPER)
    fd = ImageDraw.Draw(front)
    f_label = font("segoeuib.ttf", 11)
    text_tracked(fd, 32 * S, 34 * S, "DOCUMENT", f_label, ACCENT, 2.2 * S)
    fd.text((28 * S, 46 * S), "mdpretty", font=font("georgiab.ttf", 52), fill=INK)
    fd.line((32 * S, 130 * S, (fw // S - 32) * S, 130 * S), fill=(231, 223, 210, 255), width=2 * S)
    # paragraph lines
    for i, ww in enumerate((300, 318, 252)):
        fd.rounded_rectangle((32 * S, (150 + i * 19) * S, (32 + ww) * S, (158 + i * 19) * S), 4 * S,
                             fill=(203, 193, 179, 255))
    # bullet + text
    fd.ellipse((32 * S, 216 * S, 42 * S, 226 * S), fill=ACCENT)
    fd.rounded_rectangle((52 * S, 216 * S, 246 * S, 225 * S), 4 * S, fill=(186, 175, 161, 255))
    # code card
    cx0, cy0, cx1, cy1 = 32 * S, 248 * S, (fw // S - 32) * S, 372 * S
    fd.rounded_rectangle((cx0, cy0, cx1, cy1), 16 * S, fill=(27, 31, 40, 255))
    fd.rounded_rectangle((cx0 + 1 * S, cy0 + 1 * S, cx1 - 1 * S, cy0 + 32 * S), 14 * S, fill=(20, 23, 30, 255))
    fd.rectangle((cx0 + 1 * S, cy0 + 17 * S, cx1 - 1 * S, cy0 + 32 * S), fill=(20, 23, 30, 255))
    for i, col in enumerate(((228, 106, 92), (228, 179, 74), (91, 191, 115))):
        fd.ellipse(((cx0 // S + 16 + i * 13) * S, (cy0 // S + 12) * S,
                    (cx0 // S + 24 + i * 13) * S, (cy0 // S + 20) * S), fill=col + (255,))
    code_font = font("consolab.ttf", 13)
    lines = [
        [("#", (110, 125, 148)), ("include", (199, 146, 234)), (" <stdio.h>", (195, 232, 141))],
        [("int", (199, 146, 234)), (" main", (130, 170, 255)), ("(void) {", (154, 166, 184))],
        [("    printf", (130, 170, 255)), ("(", (154, 166, 184)), ("\"hello\\n\"", (195, 232, 141)), (");", (154, 166, 184))],
        [("    return", (199, 146, 234)), (" ", (0, 0, 0)), ("0", (247, 140, 108)), (";", (154, 166, 184))],
        [("}", (154, 166, 184))],
    ]
    for row, spans in enumerate(lines):
        xx = (cx0 // S + 18) * S
        yy = (cy0 // S + 48 + row * 17) * S
        for txt, col in spans:
            if col != (0, 0, 0):
                fd.text((xx, yy), txt, font=code_font, fill=col + (255,))
            xx += fd.textlength(txt, font=code_font)
    # footer bullets
    fd.ellipse((32 * S, 388 * S, 42 * S, 398 * S), fill=ACCENT)
    fd.rounded_rectangle((52 * S, 388 * S, 276 * S, 397 * S), 4 * S, fill=(203, 193, 179, 255))
    front_m = rounded_mask(fw, fh, 26 * S)
    front_rot = front.rotate(1.8, resample=Image.BICUBIC, expand=True)
    fm_rot = front_m.rotate(1.8, resample=Image.BICUBIC, expand=True)
    fx, fy = 500 * S, 40 * S
    add_shadow(bg, fm_rot, fx, fy, 34 * S, 85)
    bg.alpha_composite(front_rot, (fx, fy))

    # ----- floating code card -----
    cw, chh = 320 * S, 196 * S
    card = Image.new("RGBA", (cw, chh), (0, 0, 0, 0))
    cd = ImageDraw.Draw(card)
    cd.rounded_rectangle((0, 0, cw - 1, chh - 1), 20 * S, fill=(27, 31, 40, 255))
    cd.rounded_rectangle((1 * S, 1 * S, cw - 1 * S, 38 * S), 19 * S, fill=(19, 22, 29, 255))
    cd.rectangle((1 * S, 20 * S, cw - 1 * S, 38 * S), fill=(19, 22, 29, 255))
    cd.line((1 * S, 38 * S, cw - 1 * S, 38 * S), fill=(52, 60, 76, 255), width=S)
    for i, col in enumerate(((228, 106, 92), (228, 179, 74), (91, 191, 115))):
        cd.ellipse(((18 + i * 15) * S, 13 * S, (27 + i * 15) * S, 22 * S), fill=col + (255,))
    cf = font("consolab.ttf", 14)
    cfl = font("consola.ttf", 14)
    card_lines = [
        [("def", (199, 146, 234)), (" slugify", (130, 170, 255)), ("(title):", (154, 166, 184))],
        [("    slug", (220, 227, 238)), (" = ", (154, 166, 184)), ("\"-\".join", (130, 170, 255)), ("(title))", (154, 166, 184))],
        [("    return", (199, 146, 234)), (" slug.", (220, 227, 238)), ("strip", (130, 170, 255)), ("(\"-\")", (195, 232, 141))],
        [("# clean, readable anchors", (110, 125, 148))],
        [("print", (130, 170, 255)), ("(", (154, 166, 184)), ("slugify", (130, 170, 255)), ("(", (154, 166, 184)), ("\"Hello World\"", (195, 232, 141)), ("))", (154, 166, 184))],
    ]
    for row, spans in enumerate(card_lines):
        xx = 22 * S
        yy = (54 + row * 24) * S
        for txt, col in spans:
            f = cfl if row == 3 else cf
            cd.text((xx, yy), txt, font=f, fill=col + (255,))
            xx += cd.textlength(txt, font=f)
    card_m = rounded_mask(cw, chh, 20 * S)
    card_rot = card.rotate(-5.5, resample=Image.BICUBIC, expand=True)
    cm_rot = card_m.rotate(-5.5, resample=Image.BICUBIC, expand=True)
    kx, ky = 790 * S, 252 * S
    add_shadow(bg, cm_rot, kx, ky, 30 * S, 105)
    bg.alpha_composite(card_rot, (kx, ky))

    # small decorative sparkles / dots
    d = ImageDraw.Draw(bg)
    for (sx, sy, r, col) in ((700, 70, 5, ACCENT_LIGHT), (930, 442, 6, ACCENT),
                             (1070, 320, 4, (150, 140, 126)), (240, 440, 5, ACCENT_LIGHT)):
        d.ellipse(((sx - r) * S, (sy - r) * S, (sx + r) * S, (sy + r) * S), fill=tuple(col[:3]) + (230,))
    # four point star
    def star(cx, cy, r, col):
        pts = []
        import math
        for i in range(8):
            ang = math.pi / 4 * i
            rr = r if i % 2 == 0 else r * 0.30
            pts.append(((cx + math.cos(ang) * rr) * S, (cy + math.sin(ang) * rr) * S))
        d.polygon(pts, fill=tuple(col[:3]) + (255,))
    star(1090, 62, 15, ACCENT)
    star(202, 92, 10, (224, 180, 140))
    star(1015, 468, 11, (201, 160, 126))

    out = bg.convert("RGB").resize((W, H), Image.LANCZOS)
    os.makedirs(os.path.dirname(os.path.abspath(OUT)), exist_ok=True)
    out.save(os.path.abspath(OUT), "PNG", optimize=True)
    print("wrote", os.path.abspath(OUT), out.size)


if __name__ == "__main__":
    main()
