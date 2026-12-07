#!/bin/bash
# Builds bluetooth.xex from this source tree, inside WSL, with xsdk at $XSDK (default ~/xsdk).
#
#   bash tools/build_plugin.sh     -> build/bluetooth.xex
#
# Applies src/plugins/xsdk-changes/xsdk.patch to xsdk first if it is not there yet.
set -e
ROOT=$(dirname "$(cd "$(dirname "$0")" && pwd)")
XSDK=${XSDK:-$HOME/xsdk}
PATCH="$ROOT/src/plugins/xsdk-changes/xsdk.patch"
cd "$XSDK"
if ! grep -q 'build/bluetooth.xex' Makefile; then
	git apply --whitespace=nowarn "$PATCH"
fi
mkdir -p plugins/bluetooth "$ROOT/build"
cp "$ROOT/src/plugins/bluetooth_module.c" plugins/bluetooth/bluetooth_module.c
make build/bluetooth.xex
cp build/bluetooth.xex "$ROOT/build/bluetooth.xex"
sha256sum "$ROOT/build/bluetooth.xex"
