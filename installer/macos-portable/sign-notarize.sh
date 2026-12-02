#!/bin/bash
# Firma QVD_Client.app de dentro hacia fuera con hardened runtime, la notariza con Apple y la grapa.
# Uso:  SIGN_ID="Developer ID Application: Nombre (TEAMID)" NOTARY_PROFILE=qvd-notary \
#           ./sign-notarize.sh /ruta/QVD_Client.app [salida.dmg]
#       SIGN_ID=- ./sign-notarize.sh /ruta/QVD_Client.app      (prueba con firma ad-hoc: no notariza)
# Ver LEEME-firma.txt. Compatible con /bin/bash 3.2 de macOS. No usa sudo ni toca preferencias.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
APP=${1:?ruta a QVD_Client.app}; DMG=${2:-}
APP=$(cd "$APP" && pwd)
: "${SIGN_ID:?SIGN_ID: identidad Developer ID Application (o - para ad-hoc)}"
ADHOC=0; [ "$SIGN_ID" = "-" ] && ADHOC=1
if [ $ADHOC = 0 ]; then : "${NOTARY_PROFILE:?NOTARY_PROFILE: perfil de notarytool (xcrun notarytool store-credentials)}"; fi
TS="--timestamp"; [ $ADHOC = 1 ] && TS="--timestamp=none"
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT

# Entitlements minimos. Con Developer ID las librerias propias van firmadas con la MISMA identidad (mismo
# Team ID), asi que la validacion de librerias del hardened runtime las acepta y no hace falta
# disable-library-validation. Con firma ad-hoc no hay Team ID: solo para esa prueba se anade.
ent() {   # ent <fichero> <audio:0|1>
    {
    echo '<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd"><plist version="1.0"><dict>'
    [ "$2" = 1 ] && echo '<key>com.apple.security.device.audio-input</key><true/>'
    [ $ADHOC = 1 ] && echo '<key>com.apple.security.cs.disable-library-validation</key><true/>'
    echo '</dict></plist>'
    } > "$1"
}
ent "$TMP/plain.plist" 0
ent "$TMP/audio.plist" 1

sign() {   # sign <ruta>   (entitlements segun el nombre: pulseaudio y la app principal usan el microfono)
    local f=$1 args=()
    local base; base=$(basename "$f")
    # Con hardened runtime, TCC atribuye el microfono al proceso responsable, la app principal
    # (com.theqvd.client), no a pulseaudio: sin el entitlement en la app, tccd ni pregunta
    # ("requires entitlement com.apple.security.device.audio-input but it is missing for responsible=...").
    # La app va la ultima y sin --deep, asi que no pisa los entitlements de pulseaudio.
    if [ "$base" = pulseaudio ] || [ "$f" = "$APP" ]; then args=(--entitlements "$TMP/audio.plist")
    elif [ $ADHOC = 1 ]; then args=(--entitlements "$TMP/plain.plist"); fi
    # servicio USB (#141): identificador propio, el que comprueba el cliente
    [ "$base" = qvd-usbipd ] && args+=(-i com.theqvd.client.usb)
    codesign --force --options runtime $TS ${args[@]+"${args[@]}"} -s "$SIGN_ID" "$f"
}
main_exec() {   # ejecutable principal de un .app: lo firma la propia .app
    local f=$1 d; d=$(dirname "$f")
    case "$d" in *.app/Contents/MacOS) ;; *) return 1;; esac
    [ "$(basename "$f")" = "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "${d%/MacOS}/Info.plist" 2>/dev/null)" ]
}

# Build de desarrollo del USB (QVD_USB_DEV_SIGNING=1: el servicio root acepta a cualquier proceso firmado con el
# identificador del cliente): nunca se firma. Marcador QVD_USB_DEV_BUILD_MARKER de qvd_usbipd_protocol.h.
# Tampoco uno que acepte firmas Apple Development (QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT, QVD_USB_APPLE_DEVELOPMENT_MARKER).
DEV_MARK=QVD-USB-DEV-BUILD-NO-DISTRIBUIR
APPLEDEV_MARK=QVD-USB-APPLE-DEVELOPMENT-NO-DISTRIBUIR
for f in "$APP/Contents/MacOS/qvd-usbipd" "$APP/Contents/Frameworks/libqvdclient.dylib"; do
    [ -f "$f" ] || continue
    if grep -q -a -F "$DEV_MARK" "$f"; then
        echo "ERROR: $f es un build de DESARROLLO del USB (QVD_USB_DEV_SIGNING=1): no se firma. Recompilar sin el."
        exit 1
    fi
    if grep -q -a -F "$APPLEDEV_MARK" "$f"; then
        echo "ERROR: $f acepta firmas Apple Development (build de pruebas): no se firma. Recompilar con SIGN_ID Developer ID."
        exit 1
    fi
done

xattr -cr "$APP"
echo "== 1. Mach-O sueltos (dylibs, plugins, modulos, ayudantes)"
find "$APP" -type f ! -path '*.framework/*' -print | while read -r f; do
    file -b "$f" | grep -q '^Mach-O' || continue
    main_exec "$f" && continue
    sign "$f"
done
echo "== 2. frameworks"
find "$APP" -name '*.framework' -type d -prune -print | while read -r fw; do sign "$fw"; done
echo "== 3. bundle auxiliar del servidor X"
for h in "$APP"/Contents/Helpers/*.app; do
    [ -d "$h" ] || continue
    sign "$h"
done
echo "== 4. app"
sign "$APP"

echo "== verificacion"
codesign --verify --deep --strict "$APP"
codesign -dv "$APP" 2>&1 | grep -E 'flags|Identifier|TeamIdentifier'
find "$APP" -type f -print | while read -r f; do
    file -b "$f" | grep -q '^Mach-O' || continue
    info=$(codesign -dv "$f" 2>&1 || true)
    case "$info" in *flags=*runtime*) ;; *) echo "SIN hardened runtime: $f"; exit 1;; esac
done
echo "todos los Mach-O llevan hardened runtime"
echo "entitlements de pulseaudio:"; codesign -d --entitlements :- "$APP/Contents/MacOS/pulseaudio" 2>/dev/null | grep -o 'com.apple[a-z.-]*' || true

if [ $ADHOC = 1 ]; then echo "Firma ad-hoc: sin notarizacion (prueba)."; else
    ZIP="$TMP/QVD_Client.zip"
    ditto -c -k --keepParent "$APP" "$ZIP"
    echo "== notarizando la app"
    xcrun notarytool submit "$ZIP" --keychain-profile "$NOTARY_PROFILE" --wait | tee "$TMP/notary.txt"
    grep -q 'status: Accepted' "$TMP/notary.txt" || {
        id=$(awk '/id:/{print $2; exit}' "$TMP/notary.txt"); xcrun notarytool log "$id" --keychain-profile "$NOTARY_PROFILE"; exit 1; }
    xcrun stapler staple "$APP"; xcrun stapler validate "$APP"
    spctl --assess --type execute --verbose=2 "$APP"
fi

if [ -n "$DMG" ]; then
    "$HERE/make-dmg.sh" "$APP" "$DMG"
    if [ $ADHOC = 0 ]; then
        codesign --force $TS -s "$SIGN_ID" "$DMG"
        xcrun notarytool submit "$DMG" --keychain-profile "$NOTARY_PROFILE" --wait | tee "$TMP/notary2.txt"
        grep -q 'status: Accepted' "$TMP/notary2.txt"
        xcrun stapler staple "$DMG"; xcrun stapler validate "$DMG"
    fi
fi
echo "OK"
