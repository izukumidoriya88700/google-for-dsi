#!/usr/bin/env python3
"""Generate default assets for Google for DS.

Creates/overwrites:
  assets/ecran_haut.png  (256x192 banner shown on the top screen)
  assets/logo.png        (128x128 app logo, also used for the splash)
  assets/icon.bmp        (32x32 Nintendo DS cartridge icon)

Replace ecran_haut.png / logo.png with your own artwork and re-run
`make assets` to regenerate the embedded data.
"""
from PIL import Image, ImageDraw

BLUE = (66, 133, 244)
RED = (219, 68, 55)
YELLOW = (244, 180, 0)
GREEN = (15, 157, 88)
DARK = (32, 33, 36)
GRAY = (154, 160, 166)
WHITE = (255, 255, 255)

FONT_SIZES = {"large": 22, "medium": 15, "small": 11}


def _try_load_font(size):
    import glob
    from PIL import ImageFont
    for pat in (
        "/usr/share/fonts/**/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/**/DejaVuSans.ttf",
        "/usr/share/fonts/**/*.ttf",
    ):
        hits = glob.glob(pat, recursive=True)
        if hits:
            try:
                return ImageFont.truetype(hits[0], size)
            except Exception:
                pass
    return ImageFont.load_default()


def make_banner(path):
    img = Image.new("RGB", (256, 192), WHITE)
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 255, 191], outline=(210, 212, 216))
    for i, col in enumerate((BLUE, RED, YELLOW, BLUE, GREEN, RED)):
        d.rectangle([18 + i * 12, 12, 30 + i * 12, 16], fill=col)
    f = _try_load_font(26)
    t = "Google"
    w = d.textlength(t, font=f)
    d.text(((256 - w) / 2, 34), t, font=f, fill=DARK)
    f2 = _try_load_font(15)
    t2 = "for DS"
    w2 = d.textlength(t2, font=f2)
    d.text(((256 - w2) / 2, 66), t2, font=f2, fill=GRAY)
    d.rounded_rectangle([24, 100, 232, 128], radius=14, outline=(200, 202, 206), width=2)
    d.text((38, 106), "Rechercher...", font=_try_load_font(13), fill=GRAY)
    d.text((28, 146), "Moteur : SearXNG", font=_try_load_font(11), fill=(120, 124, 130))
    img.save(path)
    print("wrote", path)


def make_logo(path):
    img = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([4, 4, 123, 123], fill=WHITE, outline=(200, 202, 206), width=2)
    f = _try_load_font(54)
    t = "G"
    w = d.textlength(t, font=f)
    d.text(((128 - w) / 2, 30), t, font=f, fill=BLUE)
    img.save(path)
    print("wrote", path)


def make_icon(path):
    img = Image.new("RGB", (32, 32), WHITE)
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 31, 31], fill=BLUE)
    f = _try_load_font(20)
    d.text((9, 6), "G", font=f, fill=WHITE)
    d.rectangle([4, 24, 27, 26], fill=YELLOW)
    img = img.convert("P", palette=Image.ADAPTIVE, colors=16)
    img.save(path)
    print("wrote", path)


import os

if __name__ == "__main__":
    if not os.path.exists("assets/ecran_haut.png"):
        make_banner("assets/ecran_haut.png")
    if not os.path.exists("assets/logo.png"):
        make_logo("assets/logo.png")
    if not os.path.exists("assets/icon.bmp"):
        make_icon("assets/icon.bmp")
    print("assets prets (fichiers existants conserves)")
