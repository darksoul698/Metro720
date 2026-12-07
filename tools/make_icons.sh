#!/bin/bash
# WARNING: this makes only the first 14 icons. src/dash/icons_data.c has more (49): the later ones were appended by the
# one-off scripts in tools/icon-additions/. Do NOT copy this output over src/dash/icons_data.c; icons_data.c is the master.
# The output goes to build/icons. Needs python3 with Pillow, and rsvg-convert.
set -e
ROOT=$(dirname "$(cd "$(dirname "$0")" && pwd)")
mkdir -p "$ROOT/build/icons"
python3 -I "$ROOT/tools/make_icons.py" "$ROOT/assets/svg" "$ROOT/build/icons" "$ROOT/assets/icons-png"
ls -l "$ROOT/build/icons"
