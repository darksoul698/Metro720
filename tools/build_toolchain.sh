#!/bin/bash
set -e
cd /workspaces/xsdk
ls -l tools/toolchain/build.sh
head -1 tools/toolchain/build.sh
PREFIX=/workspaces/xsdk-gcc WORK=/workspaces/xsdk-gcc-work JOBS=$(nproc) bash tools/toolchain/build.sh
/workspaces/xsdk-gcc/bin/powerpc-xsdk-elf-gcc --version | head -1
echo "TOOLCHAIN BUILD FINISHED OK"
