#!/usr/bin/env python3
import sys
from pathlib import Path
from PIL import Image, ImageDraw
CELL = 88
S = 8
folder = Path(sys.argv[1])
img = Image.new("L", (64 * S, 64 * S), 0)
d = ImageDraw.Draw(img)
# lid and its handle
d.rounded_rectangle((9 * S, 14 * S, 55 * S, 20 * S), radius=2 * S, fill=255)
d.rounded_rectangle((23 * S, 7 * S, 41 * S, 15 * S), radius=3 * S, fill=255)
d.rounded_rectangle((27 * S, 10 * S, 37 * S, 15 * S), radius=1 * S, fill=0)
# the bin, a little narrower at the bottom
d.polygon([(13 * S, 24 * S), (51 * S, 24 * S), (48 * S, 54 * S), (44 * S, 58 * S), (20 * S, 58 * S), (16 * S, 54 * S)], fill=255)
# three slots cut in it
for x in (24, 30, 36):
    d.rounded_rectangle((x * S, 30 * S, (x + 4) * S, 51 * S), radius=2 * S, fill=0)
img = img.resize((64, 64), Image.LANCZOS)
out = Image.new("RGBA", (64, 64), (255, 255, 255, 0)); out.putalpha(img)
cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0)); cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))
c_path = folder / "icons_data.c"; text = c_path.read_text()
if "/* trash */" not in text:
    data = cell.tobytes(); lines = ["\t/* trash */ {"]
    for i in range(0, len(data), 24): lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("\t},")
    end = text.rindex("};"); c_path.write_text(text[:end] + "\n".join(lines) + "\n" + text[end:])
    h = folder / "icons_data.h"; h.write_text(h.read_text().replace("ICON_DATA_COUNT = 21", "ICON_DATA_COUNT = 22"))
    f = folder / "font.h"; f.write_text(f.read_text().replace("\tICON_DISC,\n", "\tICON_DISC,\n\tICON_TRASH,\n", 1))
    m = folder / "main.c"; t = m.read_text()
    t = t.replace("{ ICON_IMAGE, ICON_IMAGE, ICON_HOME, ICON_FOLDER }", "{ ICON_IMAGE, ICON_IMAGE, ICON_HOME, ICON_TRASH }")
    t = t.replace('"Removes its files from the hard drive. This can\'t be undone.", 0, ICON_FOLDER)', '"Removes its files from the hard drive. This can\'t be undone.", 0, ICON_TRASH)')
    m.write_text(t)
sheet = Image.new("RGBA", (CELL * 2, CELL * 2), (96, 150, 60, 255)); sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.LANCZOS), (0, 0)); sheet.convert("RGB").save(folder.parent / "icon_trash_preview.png")
print("ok")
