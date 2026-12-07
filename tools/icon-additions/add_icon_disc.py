#!/usr/bin/env python3
import sys
from pathlib import Path
from PIL import Image, ImageDraw
CELL = 88
S = 8
folder = Path(sys.argv[1])
img = Image.new("L", (64 * S, 64 * S), 0)
d = ImageDraw.Draw(img)
d.ellipse((4 * S, 4 * S, 60 * S, 60 * S), fill=255)
d.ellipse((24 * S, 24 * S, 40 * S, 40 * S), fill=0)
d.ellipse((27 * S, 27 * S, 37 * S, 37 * S), fill=255)
d.ellipse((30 * S, 30 * S, 34 * S, 34 * S), fill=0)
d.arc((10 * S, 10 * S, 54 * S, 54 * S), 200, 290, fill=0, width=3 * S)
img = img.resize((64, 64), Image.LANCZOS)
out = Image.new("RGBA", (64, 64), (255, 255, 255, 0)); out.putalpha(img)
cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0)); cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))
c_path = folder / "icons_data.c"; text = c_path.read_text()
if "/* disc */" not in text:
    data = cell.tobytes(); lines = ["\t/* disc */ {"]
    for i in range(0, len(data), 24): lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("\t},")
    end = text.rindex("};"); c_path.write_text(text[:end] + "\n".join(lines) + "\n" + text[end:])
    h = folder / "icons_data.h"; h.write_text(h.read_text().replace("ICON_DATA_COUNT = 20", "ICON_DATA_COUNT = 21"))
sheet = Image.new("RGBA", (CELL * 2, CELL * 2), (96, 150, 60, 255)); sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.LANCZOS), (0, 0)); sheet.convert("RGB").save(folder.parent / "icon_disc_preview.png")
print("ok")
