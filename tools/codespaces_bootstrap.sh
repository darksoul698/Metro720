#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export XSDK="${XSDK:-/workspaces/xsdk}"
export TOOLCHAIN="${TOOLCHAIN:-/workspaces/xsdk-gcc}"
export WORK="${WORK:-/tmp/metro720-build}"
DIST_DIR="${REPO_DIR}/build/Metro720"

echo "==> [1/5] Instalando pacotes base do Debian..."
bash "${REPO_DIR}/tools/setup_pkgs.sh"

echo "==> [2/5] Clonando xsdk e aplicando patches antes da toolchain..."
if [ ! -d "${XSDK}" ]; then
    git clone https://github.com/xenosworks/xsdk.git "${XSDK}"
fi

cd "${XSDK}"
for patch_file in "${REPO_DIR}"/src/plugins/xsdk-changes/*.patch; do
    if [ -f "${patch_file}" ]; then
        if git apply --check "${patch_file}" 2>/dev/null; then
            git apply "${patch_file}"
            echo "Patch aplicado: $(basename "${patch_file}")"
        fi
    fi
done

echo "==> [3/5] Compilando Toolchain GCC 15.3 PowerPC (xsdk-gcc)..."
cd "${REPO_DIR}"
if [ ! -x "${TOOLCHAIN}/bin/powerpc-xsdk-elf-gcc" ]; then
    bash tools/build_toolchain.sh
    rm -rf /tmp/gcc-build* /root/gcc-build* 2>/dev/null || true
fi

echo "==> [4/5] Compilando Metro 720 + Plugins..."
bash tools/build.sh
bash tools/build_plugin.sh
bash tools/build_exfat.sh

echo "==> [5/5] Montando pacote final em build/Metro720/..."
mkdir -p "${DIST_DIR}/Plugins" "${DIST_DIR}/Cores" "${DIST_DIR}/Apps" "${DIST_DIR}/data"
cp -f "${REPO_DIR}/build/Metrodash.xex" "${DIST_DIR}/default.xex"
cp -f "${REPO_DIR}/build/bluetooth.xex" "${DIST_DIR}/Plugins/bluetooth.xex"
[ -f "${XSDK}/build/exfat.xex" ] && cp -f "${XSDK}/build/exfat.xex" "${DIST_DIR}/Plugins/exfat.xex"
cp -rf "${REPO_DIR}/assets/sounds" "${DIST_DIR}/"
cp -rf "${REPO_DIR}/assets/fonts" "${DIST_DIR}/"

echo "Pacote Metro 720 pronto:"
ls -lh "${DIST_DIR}" "${DIST_DIR}/Plugins"
