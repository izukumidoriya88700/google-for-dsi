#!/usr/bin/env python3
"""Genere source/arm9/gen_wifi.h : icones de signal WiFi en RGBA brut 32x32.

Entrees : assets/wifi_light_0..4.png et assets/wifi_dark_0..4.png
          (niveau 0 = deconnecte).
Sortie  : const unsigned char wifi_icon_rgba[10][32*32*4] (ordre : clair 0-4,
          puis sombre 0-4), reduites en 32x32 (nearest + alpha lisse).
"""
import os

try:
    from PIL import Image
except ImportError:
    raise SystemExit("PIL requis : pip install pillow")

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "source", "arm9", "gen_wifi.h")

SIZE = 32
FILES = ["wifi_light_%d.png" % i for i in (0, 1, 2, 3, 4)] + \
        ["wifi_dark_%d.png" % i for i in (0, 1, 2, 3, 4)]


def main() -> None:
    datas = []
    for name in FILES:
        path = os.path.join(ROOT, "assets", name)
        img = Image.open(path).convert("RGBA")
        img = img.resize((SIZE, SIZE), Image.LANCZOS)
        datas.append(img.tobytes())

    with open(OUT, "w") as f:
        f.write("// Genere par tools/gen_wifi_icons.py - ne pas editer.\n")
        f.write("// Icones signal WiFi 32x32 RGBA : clair 1-4 puis sombre 1-4.\n")
        f.write("#pragma once\n\n")
        f.write("#define WIFI_ICON_SIZE %d\n" % SIZE)
        f.write("#define WIFI_ICON_COUNT %d\n\n" % len(datas))
        f.write("static const unsigned char wifi_icon_rgba[%d][%d] = {\n"
                % (len(datas), SIZE * SIZE * 4))
        for data in datas:
            f.write("    {")
            for i in range(0, len(data), 16):
                if i:
                    f.write(",")
                if i % 64 == 0:
                    f.write("\n     ")
                f.write(",".join(str(b) for b in data[i:i + 16]))
            f.write("},\n")
        f.write("};\n")
    print("gen_wifi.h : %d icones %dx%d" % (len(datas), SIZE, SIZE))


if __name__ == "__main__":
    main()
