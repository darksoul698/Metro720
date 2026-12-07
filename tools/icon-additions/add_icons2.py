#!/usr/bin/env python3
"""Appends a folder icon and an install icon (white shapes with alpha, tinted by the dashboard) to icons_data.c / .h."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

CELL = 88
S = 8
folder = Path(sys.argv[1])


def mask_icon(draw_fn):
    img = Image.new("L", (64 * S, 64 * S), 0)
    d = ImageDraw.Draw(img)
    draw_fn(d)
    img = img.resize((64, 64), Image.LANCZOS)
    out = Image.new("RGBA", (64, 64), (255, 255, 255, 0))
    out.putalpha(img)
    cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0))
    cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))
    return cell


def folder_icon(d):
    # the back with its tab, a gap, and the front panel below
    d.rounded_rectangle((5 * S, 14 * S, 59 * S, 54 * S), radius=5 * S, fill=255)
    d.polygon([(5 * S, 9 * S), (25 * S, 9 * S), (31 * S, 15 * S), (5 * S, 15 * S)], fill=255)
    d.rounded_rectangle((1 * S, 26 * S, 63 * S, 56 * S), radius=5 * S, fill=0)
    d.rounded_rectangle((5 * S, 29 * S, 59 * S, 54 * S), radius=4 * S, fill=255)

def install_icon(d):
    # an arrow down into a tray
    d.rectangle((26 * S, 6 * S, 38 * S, 30 * S), fill=255)
    d.polygon([(14 * S, 28 * S), (50 * S, 28 * S), (32 * S, 47 * S)], fill=255)
    d.rounded_rectangle((8 * S, 40 * S, 14 * S, 56 * S), radius=2 * S, fill=255)
    d.rounded_rectangle((50 * S, 40 * S, 56 * S, 56 * S), radius=2 * S, fill=255)
    d.rounded_rectangle((8 * S, 51 * S, 56 * S, 57 * S), radius=2 * S, fill=255)


cells = [("folder", mask_icon(folder_icon)), ("install", mask_icon(install_icon))]
c_path = folder / "icons_data.c"
text = c_path.read_text()
if "/* folder */" not in text:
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
    h_path.write_text(h_path.read_text().replace("ICON_DATA_COUNT = 18", "ICON_DATA_COUNT = 20"))
sheet = Image.new("RGBA", (CELL * 4, CELL * 2), (96, 150, 60, 255))
for i, (_, cell) in enumerate(cells):
    sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.LANCZOS), (i * CELL * 2, 0))
sheet.convert("RGB").save(folder.parent / "icons2_preview.png")
print("ok")

