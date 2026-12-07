#!/usr/bin/env python3
"""Turns the chosen SVG icons into the dashboard's icon cells: C arrays of RGBA bytes, one 96x96 cell each, with the
shape fitted into the middle 64x64. Single-colour icons ('tint') keep only their shape, as white with alpha, so the
dashboard can colour them; the button icons keep their own colours."""
import io
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image

CELL = 88
DESIGN = 64
OVERSAMPLE = 4

# (name, svg path, tint). The order is font.h's: controller, server, A, Y, LB, RB.
ICONS = [
    ("controller", "NEW:controller.png", True),
    ("server", "NEW:icons8-connect-64.png", True),
    ("a", "Xbox Controller Icons Free (Community)/a-filled-green.svg", False),
    ("y", "Xbox Controller Icons Free (Community)/y-filled-yellow.svg", False),
    ("lb", "Xbox Controller Icons Free (Community)/left-bumper.svg", False),
    ("rb", "Xbox Controller Icons Free (Community)/right-bumper.svg", False),
    ("ethernet", "GEN:ethernet", True),
    ("b", "Xbox Controller Icons Free (Community)/b-filled red.svg", False),
    ("x", "Xbox Controller Icons Free (Community)/x-filled-blue.svg", False),
    ("albums", "albums-outline-svgrepo-com.svg", True),
    ("image", "GEN:image", True),
    ("palette", "GEN:palette", True),
    ("home", "GEN:home", True),
    ("speaker", "GEN:speaker", True),
]


def svg_size(text):
    match = re.search(r'viewBox="([\d.\s-]+)"', text)
    _, _, w, h = (float(v) for v in match.group(1).split())
    return w, h


NEW_DIR = Path(sys.argv[3]) if len(sys.argv) > 3 else None


def generate_ethernet():
    """A network port: a body with a notch at the bottom and a row of contacts inside, as white on transparent."""
    from PIL import ImageDraw
    s = 8
    img = Image.new("L", (64 * s, 64 * s), 0)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((6 * s, 12 * s, 58 * s, 52 * s), radius=5 * s, fill=255)
    d.rectangle((24 * s, 44 * s, 40 * s, 52 * s), fill=0)
    d.rectangle((16 * s, 44 * s, 24 * s, 46 * s), fill=0)
    d.rectangle((40 * s, 44 * s, 48 * s, 46 * s), fill=0)
    d.rectangle((13 * s, 12 * s, 51 * s, 38 * s), fill=0)
    for i in range(6):
        x = (16 + i * 6) * s
        d.rectangle((x, 20 * s, x + 3 * s, 38 * s), fill=255)
    d.rectangle((13 * s, 12 * s, 51 * s, 18 * s), fill=255)
    img = img.resize((64, 64), Image.LANCZOS)
    out = Image.new("RGBA", (64, 64), (255, 255, 255, 0))
    out.putalpha(img)
    return out


def _mask_icon(draw_fn):
    from PIL import ImageDraw
    s = 8
    img = Image.new("L", (64 * s, 64 * s), 0)
    d = ImageDraw.Draw(img)
    draw_fn(d, s)
    img = img.resize((64, 64), Image.LANCZOS)
    out = Image.new("RGBA", (64, 64), (255, 255, 255, 0))
    out.putalpha(img)
    return out


def generate_image():
    def f(d, s):
        d.rounded_rectangle((6 * s, 12 * s, 58 * s, 52 * s), radius=6 * s, fill=255)
        d.rounded_rectangle((11 * s, 17 * s, 53 * s, 47 * s), radius=3 * s, fill=0)
        d.polygon([(11 * s, 47 * s), (24 * s, 28 * s), (33 * s, 40 * s), (40 * s, 32 * s), (53 * s, 47 * s)], fill=255)
        d.ellipse((38 * s, 20 * s, 48 * s, 30 * s), fill=255)
    return _mask_icon(f)


def generate_palette():
    def f(d, s):
        d.ellipse((6 * s, 8 * s, 58 * s, 56 * s), fill=255)
        d.ellipse((38 * s, 38 * s, 54 * s, 54 * s), fill=0)
        for cx, cy in ((20, 26), (30, 17), (43, 21), (17, 40)):
            d.ellipse(((cx - 4) * s, (cy - 4) * s, (cx + 4) * s, (cy + 4) * s), fill=0)
    return _mask_icon(f)


def generate_home():
    def f(d, s):
        d.polygon([(32 * s, 6 * s), (60 * s, 31 * s), (52 * s, 31 * s), (52 * s, 56 * s), (12 * s, 56 * s),
                   (12 * s, 31 * s), (4 * s, 31 * s)], fill=255)
        d.rectangle((26 * s, 38 * s, 38 * s, 56 * s), fill=0)
    return _mask_icon(f)


def generate_speaker():
    def f(d, s):
        d.rectangle((6 * s, 24 * s, 18 * s, 40 * s), fill=255)
        d.polygon([(18 * s, 24 * s), (34 * s, 10 * s), (34 * s, 54 * s), (18 * s, 40 * s)], fill=255)
        d.arc((26 * s, 20 * s, 46 * s, 44 * s), -50, 50, fill=255, width=5 * s)
        d.arc((22 * s, 12 * s, 56 * s, 52 * s), -50, 50, fill=255, width=5 * s)
    return _mask_icon(f)


def rasterise(path):
    if path == "GEN:speaker":
        return generate_speaker()
    if path == "GEN:image":
        return generate_image()
    if path == "GEN:palette":
        return generate_palette()
    if path == "GEN:home":
        return generate_home()
    if path.startswith("GEN:"):
        return generate_ethernet()
    if path.startswith("NEW:"):
        image = Image.open(NEW_DIR / path[4:]).convert("RGBA")
        scale = DESIGN / max(image.size)
        return image.resize((max(1, round(image.width * scale)), max(1, round(image.height * scale))), Image.LANCZOS)
    text = Path(path).read_text(encoding="utf-8")
    w, h = svg_size(text)
    scale = DESIGN / max(w, h)
    out_w, out_h = max(1, round(w * scale)), max(1, round(h * scale))
    big_w, big_h = out_w * OVERSAMPLE, out_h * OVERSAMPLE
    png = subprocess.run(["rsvg-convert", "-w", str(big_w), "-h", str(big_h), path], check=True,
                         capture_output=True).stdout
    image = Image.open(io.BytesIO(png)).convert("RGBA")
    return image.resize((out_w, out_h), Image.LANCZOS)


def dilate_colour(image):
    """Gives fully transparent pixels the colour of their neighbours, so linear filtering doesn't darken the edges."""
    pixels = image.load()
    w, h = image.size
    for _ in range(4):
        changed = []
        for y in range(h):
            for x in range(w):
                r, g, b, a = pixels[x, y]
                if a:
                    continue
                total = [0, 0, 0]
                count = 0
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        nx, ny = x + dx, y + dy
                        if 0 <= nx < w and 0 <= ny < h and pixels[nx, ny][3]:
                            nr, ng, nb, _ = pixels[nx, ny]
                            total[0] += nr
                            total[1] += ng
                            total[2] += nb
                            count += 1
                if count:
                    changed.append((x, y, (total[0] // count, total[1] // count, total[2] // count, 0)))
        for x, y, value in changed:
            pixels[x, y] = value


def make_cell(path, tint):
    shape = rasterise(path)
    if tint:
        alpha = shape.getchannel("A")
        shape = Image.merge("RGBA", (Image.new("L", shape.size, 255),) * 3 + (alpha,))
    else:
        dilate_colour(shape)
    cell = Image.new("RGBA", (CELL, CELL), (255, 255, 255, 0) if tint else (0, 0, 0, 0))
    left = (CELL - shape.width) // 2
    top = (CELL - shape.height) // 2
    cell.paste(shape, (left, top))
    if not tint:
        dilate_colour(cell)
    return cell


def main():
    source = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    cells = [make_cell(svg if svg[:4] in ("NEW:", "GEN:") else str(source / svg), tint) for _, svg, tint in ICONS]
    lines = ["// Generated by make_icons.py from the chosen SVG icons: RGBA bytes, one 96x96 cell each.",
             "#include \"icons_data.h\"", "", "const unsigned char dash_icon_pixels[ICON_DATA_COUNT][ICON_DATA_BYTES] = {"]
    for (name, _, _), cell in zip(ICONS, cells):
        data = cell.tobytes()
        lines.append(f"\t/* {name} */ {{")
        for i in range(0, len(data), 24):
            lines.append("\t\t" + ",".join(str(b) for b in data[i:i + 24]) + ",")
        lines.append("\t},")
    lines.append("};")
    (out_dir / "icons_data.c").write_text("\n".join(lines) + "\n")
    (out_dir / "icons_data.h").write_text(
        "#ifndef DASH_ICONS_DATA_H\n#define DASH_ICONS_DATA_H\n\nenum { ICON_DATA_COUNT = %d, ICON_DATA_CELL = %d, "
        "ICON_DATA_BYTES = %d * %d * 4 };\n\nextern const unsigned char dash_icon_pixels[ICON_DATA_COUNT][ICON_DATA_BYTES];\n\n#endif\n"
        % (len(ICONS), CELL, CELL, CELL))
    # A preview on the dashboard's dark colour, at 2x.
    sheet = Image.new("RGBA", (CELL * len(cells) * 2, CELL * 2), (12, 15, 20, 255))
    for i, cell in enumerate(cells):
        shown = cell.copy()
        if ICONS[i][2]:
            # Tinted ones shown in the accent green.
            alpha = shown.getchannel("A")
            shown = Image.merge("RGBA", (Image.new("L", shown.size, 122), Image.new("L", shown.size, 193),
                                         Image.new("L", shown.size, 67), alpha))
        shown = shown.resize((CELL * 2, CELL * 2), Image.NEAREST)
        sheet.alpha_composite(shown, (i * CELL * 2, 0))
    sheet.convert("RGB").save(out_dir / "icons_preview.png")
    print("wrote", len(cells), "icons")


main()

