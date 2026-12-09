# Metro 720 (Build Customizado sem FFmpeg)

Fork customizado do dashboard **Metro 720** (`Metrodash.xex`) para Xbox 360, adaptado para compilação simplificada em Linux / GitHub Codespaces **sem dependência do FFmpeg**.

## Principais Alterações

* **Remoção do FFmpeg:** Eliminadas as referências às bibliotecas `libavformat`, `libavcodec`, `libswresample` e `libavutil` em `tools/build.sh` e `src/dash/CMakeLists.txt`, reduzindo complexidade, tempo de build e uso de disco.
* **Stub do Player de Vídeo (`src/dash/video_stub.c`):** Substituição de `video.c`, `player.c` e `subs.c` por implementações mínimas compatíveis com `video_ui.h` sob `-Wall -Wextra -Werror` (o player integrado retorna `"Video player disabled"` de forma segura).
* **Cabeçalhos desacoplados:** `src/dash/player.h` ajustado sem `#include <libavutil/frame.h>` e `src/dash/subs.h` copiado para `src/dash/`.
* **Automação para Codespaces:** Scripts em `tools/` (`build.sh`, `build_exfat.sh`, `build_toolchain.sh`, `codespaces_bootstrap.sh`, `setup_pkgs.sh`) atualizados para o ambiente `/workspaces` e preparação automática de `libxsdk.a` e `libxsc.so`.

## Requisitos de Build (Linux / Codespaces)

* `xsdk` em `/workspaces/xsdk` (com patches de `src/plugins/xsdk-changes/` e sem `-lstdc++` em `cmake/xsdk.cmake`).
* Toolchain PowerPC (`powerpc-xsdk-elf-gcc`) em `/workspaces/xsdk-gcc`.
* Pacotes de host: `cmake`, `ninja-build`, `python3` e `glslang-tools`.

## Como Compilar

### Dashboard (`Metrodash.xex`)
~~bash
export XSDK="/workspaces/xsdk"
export TOOLCHAIN="/workspaces/xsdk-gcc"
export WORK="/workspaces/metro720-build"
bash tools/build.sh
~~
Gera: `build/Metrodash.xex`

### Plugins (`bluetooth.xex` e `exfat.xex`)
~~bash
export XSDK="/workspaces/xsdk"
export TOOLCHAIN="/workspaces/xsdk-gcc/bin/powerpc-xsdk-elf-"
bash tools/build_plugin.sh
bash tools/build_exfat.sh
cp /workspaces/xsdk/build/exfat.xex build/
~~
Gera: `build/bluetooth.xex` e `build/exfat.xex`
