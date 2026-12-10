#!/bin/bash
set -e
TAG="${1:-v0.1.0}"
REPO="darksoul698/Metro720"
BUILD_DIR="/workspaces/Metro720/build"

for f in Metrodash.xex updater.xex bluetooth.xex exfat.xex; do
        [ -f "$BUILD_DIR/$f" ] || { echo "Faltando $BUILD_DIR/$f"; exit 1; }
done

SHA_CORE=$(sha256sum "$BUILD_DIR/Metrodash.xex" | awk '{print $1}')
SZ_CORE=$(stat -c%s "$BUILD_DIR/Metrodash.xex")
SHA_BT=$(sha256sum "$BUILD_DIR/bluetooth.xex" | awk '{print $1}')
SZ_BT=$(stat -c%s "$BUILD_DIR/bluetooth.xex")
SHA_EXFAT=$(sha256sum "$BUILD_DIR/exfat.xex" | awk '{print $1}')
SZ_EXFAT=$(stat -c%s "$BUILD_DIR/exfat.xex")

cat <<JSON > "$BUILD_DIR/update.json"
{
  "project": "Metro 720",
  "version": "$TAG",
  "resolution": "1920x1080",
  "channel": "stable",
  "notes_pt": "Fase 1: 1080p nativo em passe unico na eDRAM, fontes HD e OTA com SHA-256.",
  "packages": [
    {
      "id": "metro720_core",
      "target": "Metrodash.xex",
      "requires_swap": true,
      "size": $SZ_CORE,
      "sha256": "$SHA_CORE",
      "url": "https://github.com/$REPO/releases/download/$TAG/Metrodash.xex"
    },
    {
      "id": "bt_plugin",
      "target": "bluetooth.xex",
      "requires_swap": false,
      "size": $SZ_BT,
      "sha256": "$SHA_BT",
      "url": "https://github.com/$REPO/releases/download/$TAG/bluetooth.xex"
    },
    {
      "id": "exfat_plugin",
      "target": "exfat.xex",
      "requires_swap": false,
      "size": $SZ_EXFAT,
      "sha256": "$SHA_EXFAT",
      "url": "https://github.com/$REPO/releases/download/$TAG/exfat.xex"
    }
  ]
}
JSON

echo "update.json gerado:"
cat "$BUILD_DIR/update.json"

gh release create "$TAG" \
        "$BUILD_DIR/Metrodash.xex" \
        "$BUILD_DIR/updater.xex" \
        "$BUILD_DIR/bluetooth.xex" \
        "$BUILD_DIR/exfat.xex" \
        "$BUILD_DIR/update.json" \
        --repo "$REPO" \
        --title "Metro 720 $TAG (1080p Nativo + OTA SHA-256)" \
        --notes "Build $TAG com framebuffer 1920x1080 em passe unico na eDRAM, fontes HD 1.5x e OTA validado via SHA-256."
