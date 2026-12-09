#!/bin/bash
# the driver is the SDK's, with this tree's changes to it
cp "$(cd "$(dirname "$0")/.." && pwd)"/src/plugins/exfat/{exfat_module.c,kernel_io.h,kernel_patch.S} /workspaces/xsdk/plugins/exfat/
cd /workspaces/xsdk
make build/exfat.xex build/host/exfat_host 2>&1 | tail -8
python3 tests/exfat_host/run.py build/host/exfat_host 2>&1 | tail -8
echo ---- host args
grep -n 'argv\|strcmp' tests/exfat_host/exfat_host.c | head -30
ls -l build/exfat.xex
