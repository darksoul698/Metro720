#!/bin/bash
set -e
cd /root/xsdk
ls -l tools/toolchain/build.sh
head -1 tools/toolchain/build.sh
PREFIX=/root/xsdk-gcc WORK=/root/xsdk-gcc-work JOBS=$(nproc) bash tools/toolchain/build.sh
/root/xsdk-gcc/bin/powerpc-xsdk-elf-gcc --version | head -1
echo "TOOLCHAIN BUILD FINISHED OK"
