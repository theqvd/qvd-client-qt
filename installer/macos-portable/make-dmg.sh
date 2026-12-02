#!/bin/bash
# Crea el .dmg de distribucion: QVD_Client.app + LEEME para el usuario + enlace a Aplicaciones.
# Uso: ./make-dmg.sh /ruta/QVD_Client.app /ruta/salida.dmg      (no firma el dmg: lo hace sign-notarize.sh)
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
APP=${1:?QVD_Client.app}; DMG=${2:?salida.dmg}
VER=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")
STAGE=$(mktemp -d); trap 'rm -rf "$STAGE"' EXIT
ditto "$APP" "$STAGE/QVD_Client.app"
cp "$HERE/LEEME-usuario.txt" "$STAGE/LEEME.txt"
ln -s /Applications "$STAGE/Aplicaciones"
rm -f "$DMG"
hdiutil create -quiet -volname "QVD Client $VER" -srcfolder "$STAGE" -format UDZO -fs HFS+ -ov "$DMG"
echo "OK: $DMG"
