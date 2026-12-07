#!/bin/bash
# Builds debuglink.xex (src/plugins/debug_module.c), inside WSL, with xsdk at $XSDK (default ~/xsdk).
#
#   bash tools/build_debuglink.sh     -> build/debuglink.xex
#
# xsdk must have our changes (src/plugins/xsdk-changes/xsdk.patch; tools/build_plugin.sh applies them).
set -e
ROOT=$(dirname "$(cd "$(dirname "$0")" && pwd)")
XSDK=${XSDK:-$HOME/xsdk}
cd "$XSDK"
if ! grep -q 'DEBUGLINK_MODULE_BASE' Makefile; then
	cat "$ROOT/tools/debuglink.mk" >> Makefile
fi
mkdir -p plugins/debuglink "$ROOT/build"
cp "$ROOT/src/plugins/debug_module.c" plugins/debuglink/debug_module.c
make build/debuglink.xex
cp build/debuglink.xex "$ROOT/build/debuglink.xex"
sha256sum "$ROOT/build/debuglink.xex"
