import sys
from pathlib import Path
from PIL import Image, ImageDraw

CELL = 88
S = 8
folder = Path(sys.argv[1])
img = Image.new("L", (64 * S, 64 * S), 0)
d = ImageDraw.Draw(img)
w = 6 * S
cx, cy = 32 * S, 50 * S
# the dot, and three arcs above it
d.ellipse((cx - 5 * S, cy - 5 * S, cx + 5 * S, cy + 5 * S), fill=255)
import math
for r in (17, 28, 39):
    r *= S
    d.arc((cx - r, cy - r, cx + r, cy + r), start=225, end=315, fill=255, width=w)
    for ang in (225, 315):
        x = cx + (r - w / 2) * math.cos(math.radians(ang))
        y = cy + (r - w / 2) * math.sin(math.radians(ang))
        d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)
img = img.resize((64, 64), Image.LANCZOS)
out = Image.new("RGBA", (64, 64), (255, 255, 255, 0))
out.putalpha(img)
cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0))
cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))

c_path = folder / "icons_data.c"
text = c_path.read_text()
if "/* wifi */" not in text:
    h = folder / "icons_data.h"
    header = h.read_text()
    f = folder / "font.h"
    names = f.read_text()
    assert "ICON_DATA_COUNT = 25" in header and "\tICON_POWER,\n" in names
    data = cell.tobytes()
    lines = ["\t/* wifi */ {"]
    for i in range(0, len(data), 24):
        lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("\t},")
    end = text.rindex("};")
    c_path.write_text(text[:end] + "\n".join(lines) + "\n" + text[end:])
    h.write_text(header.replace("ICON_DATA_COUNT = 25", "ICON_DATA_COUNT = 26"))
    f.write_text(names.replace("\tICON_POWER,\n", "\tICON_POWER,\n\tICON_WIFI,\n", 1))
sheet = Image.new("RGBA", (CELL * 2, CELL * 2), (30, 90, 160, 255))
sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.LANCZOS), (0, 0))
sheet.convert("RGB").save(folder.parent / "icon_wifi_preview.png")
print("ok")
