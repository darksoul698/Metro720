# Plugins

| Path | What it is |
|---|---|
| `bluetooth_module.c` | Our plugin, `bluetooth.xex`: Bluetooth and USB DualShock 4 / DualSense, and DualSense sound over USB |
| `exfat/` | The exFAT driver, `exfat.xex`: xsdk's own plugin, changed only to follow the dashboard's Logging setting |
| `xsdk-changes/` | Our changes to xsdk (commit 9e6de98): `xsdk.patch`, and the changed files in full. Needed to build |

Build from the source folder's root (Linux or WSL): `bash tools/build_plugin.sh` writes `build/bluetooth.xex`, and
`bash tools/build_exfat.sh` writes `exfat.xex` in xsdk's `build/` folder.

`xsdk-changes/display-lut.patch` (with `src/display.c` in full) is a fix the dashboard itself needs: the SDK turned the
picture on before its own first surface was up, which flashed a screen of noise. `tools/build.sh` applies it if missing.

`xsdk-changes/` also holds our change to the compiler patch (`tools/toolchain/gcc-xsdk.patch`): apply `xsdk.patch` before
building the toolchain on a new machine.
