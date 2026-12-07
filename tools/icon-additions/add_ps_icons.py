#!/usr/bin/env python3
"""Appends the four DualShock face-button icons to icons_data.c / icons_data.h: a dark disc with the coloured symbol."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

CELL = 88
S = 8
folder = Path(sys.argv[1])


def disc():
    img = Image.new("RGBA", (64 * S, 64 * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse((0, 0, 64 * S - 1, 64 * S - 1), fill=(62, 68, 80, 255))
    return img, d


def finish(img):
    img = img.resize((64, 64), Image.LANCZOS)
    cell = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    cell.paste(img, ((CELL - 64) // 2, (CELL - 64) // 2))
    # transparent texels take the colour of the disc so filtering doesn't darken the edge
    px = cell.load()
    for y in range(CELL):
        for x in range(CELL):
            if px[x, y][3] == 0:
                px[x, y] = (62, 68, 80, 0)
    return cell


def cross():
    img, d = disc()
    c = (110, 160, 235, 255)
    w = 6 * S
    d.line((20 * S, 20 * S, 44 * S, 44 * S), fill=c, width=w)
    d.line((44 * S, 20 * S, 20 * S, 44 * S), fill=c, width=w)
    return finish(img)


def circle():
    img, d = disc()
    c = (232, 84, 90, 255)
    d.ellipse((17 * S, 17 * S, 47 * S, 47 * S), outline=c, width=6 * S)
    return finish(img)


def square():
    img, d = disc()
    c = (226, 140, 190, 255)
    d.rectangle((18 * S, 18 * S, 46 * S, 46 * S), outline=c, width=6 * S)
    return finish(img)


def triangle():
    img, d = disc()
    c = (80, 200, 170, 255)
    pts = [(32 * S, 15 * S), (49 * S, 45 * S), (15 * S, 45 * S), (32 * S, 15 * S)]
    d.line(pts, fill=c, width=5 * S, joint="curve")
    return finish(img)


cells = [("ps_cross", cross()), ("ps_circle", circle()), ("ps_square", square()), ("ps_triangle", triangle())]
c_path = folder / "icons_data.c"
text = c_path.read_text()
if "ps_cross" not in text:
    lines = []
    for name, cell in cells:
        data = cell.tobytes()
        lines.append(f"\t/* {name} */ {{")
        for i in range(0, len(data), 24):
            lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
        lines.append("\t},")
    end = text.rindex("};")
    c_path.write_text(text[:end] + "\n".join(lines) + "\n" + text[end:])
    h_path = folder / "icons_data.h"
    h = h_path.read_text().replace("ICON_DATA_COUNT = 14", "ICON_DATA_COUNT = 18")
    h_path.write_text(h)
sheet = Image.new("RGBA", (CELL * 8, CELL * 2), (12, 15, 20, 255))
for i, (_, cell) in enumerate(cells):
    sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.NEAREST), (i * CELL * 2, 0))
sheet.convert("RGB").save(folder.parent / "ps_preview.png")
print("ok")
