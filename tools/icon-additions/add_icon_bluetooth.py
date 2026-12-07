import sys
from pathlib import Path
from PIL import Image, ImageDraw
CELL = 88
S = 8
folder = Path(sys.argv[1])
img = Image.new("L", (64 * S, 64 * S), 0)
d = ImageDraw.Draw(img)
# the rune: a stem with a bow above and a bow below, crossed at the middle
pts = [(17, 22), (45, 42), (31, 54), (31, 10), (45, 22), (17, 42)]
pts = [(x * S, y * S) for x, y in pts]
w = int(6.0 * S)
d.line(pts, fill=255, width=w, joint="curve")
for x, y in (pts[0], pts[-1]):
    r = w / 2
    d.ellipse((x - r, y - r, x + r, y + r), fill=255)
img = img.resize((64, 64), Image.LANCZOS)
out = Image.new("RGBA", (64, 64), (255, 255, 255, 0)); out.putalpha(img)
cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0)); cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))
c_path = folder / "icons_data.c"; text = c_path.read_text()
if "/* bluetooth */" not in text:
    data = cell.tobytes(); lines = ["\t/* bluetooth */ {"]
    for i in range(0, len(data), 24): lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("\t},")
    end = text.rindex("};"); c_path.write_text(text[:end] + "\n".join(lines) + "\n" + text[end:])
    h = folder / "icons_data.h"; h.write_text(h.read_text().replace("ICON_DATA_COUNT = 23", "ICON_DATA_COUNT = 24"))
    f = folder / "font.h"; f.write_text(f.read_text().replace("\tICON_CHECK,\n", "\tICON_CHECK,\n\tICON_BLUETOOTH,\n", 1))
sheet = Image.new("RGBA", (CELL * 2, CELL * 2), (30, 90, 160, 255)); sheet.alpha_composite(cell.resize((CELL * 2, CELL * 2), Image.LANCZOS), (0, 0)); sheet.convert("RGB").save(folder.parent / "icon_bluetooth_preview.png")
print("ok")
