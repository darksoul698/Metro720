#!/usr/bin/env python3
"""Baixa icones oficiais Fluent UI (MIT) da Microsoft, gera SVGs proprios da Metro 720
e atualiza os slots de sistema em src/dash/icons_data.c mantendo os 49 slots intactos."""
import io
import os
import re
import subprocess
import urllib.request
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SVG_DIR = ROOT / "assets" / "svg" / "metro720"
ICONS_C = ROOT / "src" / "dash" / "icons_data.c"
CELL = 88
DESIGN = 64

BASE = "https://raw.githubusercontent.com/microsoft/fluentui-system-icons/main/assets"

# Indice em src/dash/font.h -> caminho no repositorio microsoft/fluentui-system-icons
FLUENT_SLOTS = {
    0:  ("controller", "Games/SVG/ic_fluent_games_24_filled.svg"),
    1:  ("server",     "Server/SVG/ic_fluent_server_24_filled.svg"),
    9:  ("albums",     "Apps/SVG/ic_fluent_apps_24_filled.svg"),
    10: ("image",      "Image/SVG/ic_fluent_image_24_filled.svg"),
    11: ("palette",    "Color/SVG/ic_fluent_color_24_filled.svg"),
    12: ("home",       "Home/SVG/ic_fluent_home_24_filled.svg"),
    13: ("speaker",    "Speaker 2/SVG/ic_fluent_speaker_2_24_filled.svg"),
    18: ("folder",     "Folder/SVG/ic_fluent_folder_24_filled.svg"),
    19: ("install",    "Arrow Download/SVG/ic_fluent_arrow_download_24_filled.svg"),
    21: ("trash",      "Delete/SVG/ic_fluent_delete_24_filled.svg"),
    23: ("bluetooth",  "Bluetooth/SVG/ic_fluent_bluetooth_24_filled.svg"),
    24: ("power",      "Power/SVG/ic_fluent_power_24_filled.svg"),
    25: ("wifi",       "WiFi 1/SVG/ic_fluent_wifi_1_24_filled.svg"),
    36: ("info",       "Info/SVG/ic_fluent_info_24_filled.svg"),
    38: ("pause",      "Pause/SVG/ic_fluent_pause_24_filled.svg"),
    39: ("play",       "Play/SVG/ic_fluent_play_24_filled.svg"),
    42: ("grid",       "Grid/SVG/ic_fluent_grid_24_filled.svg"),
}

CUSTOM_SVGS = {
    "metro720_ota.svg": '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path fill="#fff" d="M12 3a9 9 0 0 1 8.48 6h-2.16A7 7 0 0 0 5.3 10H8l-4 4-4-4h3.06A9 9 0 0 1 12 3zm0 18a9 9 0 0 1-8.48-6h2.16A7 7 0 0 0 18.7 14H16l4-4 4 4h-3.06A9 9 0 0 1 12 21z"/></svg>',
    "metro720_terabox.svg": '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path fill="#fff" d="M6.5 19h11a4.5 4.5 0 0 0 .9-8.9A6 6 0 0 0 6.8 8.2 4.5 4.5 0 0 0 6.5 19zm5.5-9v4.2l1.6-1.6 1.4 1.4-4 4-4-4 1.4-1.4 1.6 1.6V10h2z"/></svg>',
    "metro720_steam.svg": '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><circle cx="15.5" cy="9" r="3.5" fill="none" stroke="#fff" stroke-width="2"/><circle cx="8" cy="15.5" r="2.5" fill="none" stroke="#fff" stroke-width="2"/><path stroke="#fff" stroke-width="2.2" stroke-linecap="round" d="M13 11.2 9.8 13.8M3 13l3.2 1.4"/></svg>',
    "metro720_retro.svg": '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect x="3" y="6" width="18" height="12" rx="4" fill="none" stroke="#fff" stroke-width="2"/><path fill="#fff" d="M7 11h2V9h2v2h2v2h-2v2H9v-2H7v-2zm8.5-.5a1.2 1.2 0 1 1 0 2.4 1.2 1.2 0 0 1 0-2.4zm2.5 2a1.2 1.2 0 1 1 0 2.4 1.2 1.2 0 0 1 0-2.4z"/></svg>',
}

def svg_to_rgba_cell(svg_path: Path) -> bytes:
    png = subprocess.check_output(
        ["rsvg-convert", "-w", str(DESIGN), "-h", str(DESIGN), str(svg_path)]
    )
    img = Image.open(io.BytesIO(png)).convert("RGBA")
    canvas = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    off = (CELL - DESIGN) // 2
    canvas.paste(img, (off, off), img)
    px = bytearray(canvas.tobytes())
    # Icones monocromaticos usam RGB branco + canal alpha para receber accent_color na GPU
    for i in range(0, len(px), 4):
        if px[i + 3] > 0:
            px[i] = 255
            px[i + 1] = 255
            px[i + 2] = 255
    return bytes(px)

def main():
    SVG_DIR.mkdir(parents=True, exist_ok=True)
    for fname, body in CUSTOM_SVGS.items():
        (SVG_DIR / fname).write_text(body + "\n", encoding="utf-8")

    # Carrega os 49 blocos existentes em src/dash/icons_data.c
    src = ICONS_C.read_text(encoding="utf-8")
    m = re.search(r"(const unsigned char dash_icon_pixels\[ICON_DATA_COUNT\]\[ICON_DATA_BYTES\]\s*=\s*\{)(.*)(\};)", src, re.S)
    if not m:
        raise RuntimeError("Array dash_icon_pixels nao encontrado em src/dash/icons_data.c")
    blocks = re.findall(r"\{[^{}]*\}", m.group(2))
    if len(blocks) != 49:
        raise RuntimeError(f"Esperados 49 blocos de icones, encontrados {len(blocks)}")

    updated = 0
    for idx, (name, rel) in FLUENT_SLOTS.items():
        url = f"{BASE}/{urllib.request.quote(rel)}"
        dst = SVG_DIR / f"fluent_{idx:02d}_{name}.svg"
        try:
            urllib.request.urlretrieve(url, dst)
            raw = svg_to_rgba_cell(dst)
            assert len(raw) == CELL * CELL * 4
            hex_vals = ",".join(f"0x{b:02x}" for b in raw)
            blocks[idx] = "{" + hex_vals + "}"
            updated += 1
        except Exception as exc:
            print(f"Aviso: mantendo slot {idx} ({name}) original ({exc})")

    out = src[:m.start(2)] + "\n" + ",\n".join(blocks) + "\n" + src[m.end(2):]
    ICONS_C.write_text(out, encoding="utf-8")
    print(f"Fluent UI (MIT): {updated}/{len(FLUENT_SLOTS)} icones atualizados em icons_data.c; SVGs salvos em assets/svg/metro720/.")

if __name__ == "__main__":
    main()
