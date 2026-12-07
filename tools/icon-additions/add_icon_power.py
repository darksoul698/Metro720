import sys
from pathlib import Path
from PIL import Image, ImageDraw
CELL = 88
S = 8
folder = Path(sys.argv[1])
img = Image.new("L", (64 * S, 64 * S), 0)
d = ImageDraw.Draw(img)
w = int(6.0 * S)
cx, cy, r = 32 * S, 35 * S, 19 * S
# the ring, open at the top
d.arc((cx - r, cy - r, cx + r, cy + r), start=300, end=240, fill=255, width=w)
import math
for ang in (300, 240):
    x = cx + (r - w / 2) * math.cos(math.radians(ang)); y = cy + (r - w / 2) * math.sin(math.radians(ang))
    d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)
# the bar
d.line([(32 * S, 9 * S), (32 * S, 33 * S)], fill=255, width=w)
for y in (9 * S, 33 * S):
    d.ellipse((32 * S - w / 2, y - w / 2, 32 * S + w / 2, y + w / 2), fill=255)
img = img.resize((64, 64), Image.LANCZOS)
out = Image.new("RGBA", (64, 64), (255, 255, 255, 0)); out.putalpha(img)
cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0)); cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))
c_path = folder / "icons_data.c"; text = c_path.read_text()
if "/* power */" not in text:
    data = cell.tobytes(); lines = ["\t/* power */ {"]
    for i in range(0, len(data), 24): lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("\t},")
    end = text.rindex("};"); c_path.write_text(text[:end] + "\n".join(lines) + "\n" + text[end:])
    h = folder / "icons_data.h"; h.write_text(h.read_text().replace("ICON_DATA_COUNT = 24", "ICON_DATA_COUNT = 25"))
    f = folder / "font.h"; f.write_text(f.read_text().replace("\tICON_BLUETOOTH,\n", "\tICON_BLUETOOTH,\n\tICON_POWER,\n", 1))
sheet = Image.new("RGBA", (CELL * 2, CELL * 2), (30, 90, 160, 255)); sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.LANCZOS), (0, 0)); sheet.convert("RGB").save(folder.parent / "icon_power_preview.png")
print("ok")
