#!/bin/bash
# Monta QVD_Client.app autocontenida (Qt5 + libqvdclient + nxproxy) y la firma ad-hoc.
# Uso: DEPS_PREFIX=<prefijo de build-deps.sh> NXPROXY_BIN=/ruta/nxproxy [XSERVER_DIR=...] ./build-portable.sh [directorio_de_trabajo]
# QVD_ENABLE_USB_MACOS=1 (apagado por defecto): incluye el servicio USB qvd-usbipd (build-usbipd.sh, #141); el cliente
#   ofrece USB si la app lo lleva y el macOS es 13.3 o posterior.
#   QVD_USB_DEV_SIGNING=1: SOLO DESARROLLO con firma ad-hoc: cliente y servicio se reconocen solo por el identificador
#   de firma (com.theqvd.client / com.theqvd.client.usb), sin equipo. No distribuir nunca una app asi: falla con
#   SIGN_ID distinto de "-", sign-notarize.sh no la firma y, si se firma a mano con un equipo, el USB no arranca.
# Todo sale para MACOSX_DEPLOYMENT_TARGET (13.0, fetch-src.sh): Qt 5 de Homebrew (11.0) y el resto de dylibs de
# DEPS_PREFIX; al final falla si algun Mach-O del bundle pide un macOS posterior.
# Para distribuir: sustituir SIGN_ID por "Developer ID Application: ..." (+ hardened runtime y notarizacion).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); SRC="$HERE/../../qtclient"; . "$HERE/fetch-src.sh"
: "${DEPS_PREFIX:?prefijo de build-deps.sh}"; export DEPS_PREFIX
WORK=${1:-$PWD/build-macos}; mkdir -p "$WORK"; WORK=$(cd "$WORK" && pwd)
QT=${QT_PREFIX:-/opt/homebrew/opt/qt@5}; export PATH="$QT/bin:$PATH"
SIGN_ID=${SIGN_ID:--}
: "${NXPROXY_BIN:?ruta al nxproxy compilado (build-nxproxy.sh)}"
export QVD_VERSION_MAJOR=5 QVD_VERSION_MINOR=2 QVD_VERSION_REVISION=${QVD_VERSION_REVISION:-0}
client_args=(-DQVD_USBIPD_DEV_SERVICE_ID=)
export QVD_USB_DEV_SIGNING=${QVD_USB_DEV_SIGNING:-0}   # build-usbipd.sh lo lee
if [ "$QVD_USB_DEV_SIGNING" = 1 ]; then
    # El modo de desarrollo deja hablar con el servicio root a cualquier proceso firmado (tambien ad-hoc) con el
    # identificador del cliente: con una firma de equipo seria distribuible. Solo ad-hoc.
    [ "$SIGN_ID" = "-" ] || { echo "ERROR: QVD_USB_DEV_SIGNING=1 solo con firma ad-hoc (SIGN_ID=-), no con '$SIGN_ID'"; exit 1; }
    echo "AVISO: QVD_USB_DEV_SIGNING=1, build de DESARROLLO del USB (firma solo por identificador): no distribuir"
    client_args=(-DQVD_USBIPD_DEV_SERVICE_ID=com.theqvd.client.usb)
fi
# Requisito de firma entre cliente y servicio USB: Developer ID del equipo. Con un certificado "Apple Development"
# (pruebas, p. ej. el de un miembro del equipo en este Mac) se relaja a equipo + identificador; esa app no se
# distribuye (sign-notarize.sh la rechaza).
export QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=0   # build-usbipd.sh lo lee
appledev=0
if [ "$SIGN_ID" != "-" ]; then   # SIGN_ID por nombre o por huella sha1 (sin tuberias: pipefail y grep -q)
    while IFS= read -r l; do
        case "$l" in *'"Apple Development: '*) case "$l" in *"$SIGN_ID"*) appledev=1 ;; esac ;; esac
    done <<< "$(security find-identity -v -p codesigning 2>/dev/null || true)"
fi
if [ $appledev = 1 ]; then
    echo "AVISO: SIGN_ID es un certificado Apple Development: USB con requisito de firma de PRUEBAS (equipo +"
    echo "       identificador, sin Developer ID). No distribuir esta app."
    QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=1
fi
client_args+=(-DQVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=$([ "$QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT" = 1 ] && echo ON || echo OFF))
cmake -S "$SRC" -B "$WORK/b" -DCMAKE_PREFIX_PATH="$QT" -DENABLE_USBIP=OFF -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOSX_DEPLOYMENT_TARGET" "${client_args[@]}"
cmake --build "$WORK/b" -j"$(sysctl -n hw.ncpu)"
APP="$WORK/QVD_Client.app"; rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/i18n" "$APP/Contents/Frameworks"
cp "$SRC/gui/Info.plist" "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString $QVD_VERSION_MAJOR.$QVD_VERSION_MINOR.$QVD_VERSION_REVISION" \
    "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Set :LSMinimumSystemVersion $MACOSX_DEPLOYMENT_TARGET" "$APP/Contents/Info.plist"
cp "$WORK/b/gui/QVD_Client" "$APP/Contents/MacOS/"
cp "$WORK/b/libqvdclient/libqvdclient.dylib" "$APP/Contents/Frameworks/"
cp "$WORK/b/gui/i18n/"*.qm "$APP/Contents/Resources/i18n/"
cp "$SRC/gui/pixmaps/qvd.icns" "$APP/Contents/Resources/QVD_Client.icns"
cp "$NXPROXY_BIN" "$APP/Contents/MacOS/nxproxy"
install_name_tool -add_rpath "@executable_path/../Frameworks" "$APP/Contents/MacOS/QVD_Client" 2>/dev/null || true
# libqoffscreen: permite pruebas sin GUI (QT_QPA_PLATFORM=offscreen); macdeployqt la reescribe si ya esta
mkdir -p "$APP/Contents/PlugIns/platforms"
cp "$QT/plugins/platforms/libqoffscreen.dylib" "$APP/Contents/PlugIns/platforms/"
macdeployqt "$APP" -always-overwrite
# Sin plugins TIFF ni WebP (el cliente no usa esas imagenes; arrastraban libtiff, libwebp, liblzma...)
rm -f "$APP"/Contents/PlugIns/imageformats/libq{tiff,webp}.dylib
# macdeployqt copia de Homebrew las dylibs que no son Qt (glib, pcre2, zstd, libintl, libpng, md4c, freetype,
# libjpeg), compiladas alli para el macOS de ese Mac: se sustituyen por las de DEPS_PREFIX (mismas versiones y
# compatibilidad ABI); las que no estan alli (libtiff, libwebp... de los plugins quitados) se borran y
# "bundle-dylibs.py --prune" comprueba al final que ninguna referencia queda sin resolver.
for f in "$APP"/Contents/Frameworks/*.dylib; do
    n=$(basename "$f"); [ "$n" = libqvdclient.dylib ] && continue
    [ -f "$DEPS_PREFIX/lib/$n" ] || { echo "fuera (no esta en DEPS_PREFIX): $n"; rm -f "$f"; continue; }
    rm -f "$f"; cp "$DEPS_PREFIX/lib/$n" "$f"; chmod u+w "$f"; install_name_tool -id "@rpath/$n" "$f"
done
specs=(); for f in "$APP"/Contents/Frameworks/*.dylib; do specs+=("@loader_path=$f"); done
"$HERE/bundle-dylibs.py" "$APP/Contents/Frameworks" "${specs[@]}"
# Servidor X propio (build-xserver.sh): X11.bin en un bundle auxiliar sin icono en el Dock, helpers en
# Contents/MacOS, datos xkb y fuentes en Resources. Sin XSERVER_DIR la app usa el XQuartz instalado.
if [ -n "${XSERVER_DIR:-}" ]; then
    mkdir -p "$APP/Contents/Helpers"
    cp -R "$XSERVER_DIR/QVD X Server.app" "$APP/Contents/Helpers/"
    HELP="$APP/Contents/Helpers/QVD X Server.app/Contents/MacOS"
    # xkbcomp y xauth no tocan la interfaz grafica: en Contents/MacOS. quartz-wm (usa AppKit) y los que
    # hablan con el servidor X van DENTRO del bundle auxiliar (LSUIElement): si estuvieran en
    # QVD_Client.app/Contents/MacOS, macOS los identifica como la app QVD y pone un segundo icono en el Dock.
    cp "$XSERVER_DIR/bin/xkbcomp" "$XSERVER_DIR/bin/xauth" "$APP/Contents/MacOS/"
    cp "$XSERVER_DIR/bin/quartz-wm" "$HELP/"; chmod u+w "$APP/Contents/MacOS/"* "$HELP/"*
    cp -R "$XSERVER_DIR/xkb" "$APP/Contents/Resources/xkb"
    mkdir -p "$APP/Contents/Resources/fonts"; cp -R "$XSERVER_DIR/fonts/misc" "$APP/Contents/Resources/fonts/misc"
    mkdir -p "$APP/Contents/Resources/licencias"; cp "$XSERVER_DIR/licencias/"* "$APP/Contents/Resources/licencias/"
    XP="${HOMEBREW_PREFIX:-/opt/homebrew}/opt/xorgproto/include"
    cc -O2 $QVD_MIN -I"$DEPS_PREFIX/include" -I"$XP" -L"$DEPS_PREFIX/lib" \
        "$HERE/xserver/qvd-xraise.c" -o "$HELP/qvd-xraise" -lX11 -lAppleWM
    cc -O2 $QVD_MIN -I"$DEPS_PREFIX/include" -I"$XP" -L"$DEPS_PREFIX/lib" \
        "$HERE/xserver/qvd-xlocaluser.c" -o "$HELP/qvd-xlocaluser" -lX11
    XAPP="$APP/Contents/Helpers/QVD X Server.app/Contents/MacOS/X11.bin"
    "$HERE/bundle-dylibs.py" "$APP/Contents/Frameworks" \
        "@executable_path/../../../../Frameworks=$XAPP" \
        "@executable_path/../Frameworks=$APP/Contents/MacOS/xkbcomp" \
        "@executable_path/../Frameworks=$APP/Contents/MacOS/xauth" \
        "@executable_path/../../../../Frameworks=$HELP/quartz-wm" \
        "@executable_path/../../../../Frameworks=$HELP/qvd-xraise" \
        "@executable_path/../../../../Frameworks=$HELP/qvd-xlocaluser"
fi
# Sonido: PulseAudio minimo de build-deps.sh con solo los modulos que usa el cliente. Opcional: sin el
# la app sale sin audio (la sesion funciona igual, con audio.sound.enable=0).
PA=$DEPS_PREFIX
if [ -x "$PA/bin/pulseaudio" ]; then
    cp "$PA/bin/pulseaudio" "$APP/Contents/MacOS/pulseaudio"; chmod u+w "$APP/Contents/MacOS/pulseaudio"
    MOD="$APP/Contents/PlugIns/pulseaudio-modules"; mkdir -p "$MOD"
    for m in module-cli module-native-protocol-tcp module-native-protocol-unix \
             module-coreaudio-detect module-coreaudio-device module-null-sink module-always-sink; do
        cp "$PA/lib/pulseaudio/modules/$m.so" "$MOD/"; chmod u+w "$MOD/$m.so"
    done
    specs=("@executable_path/../Frameworks=$APP/Contents/MacOS/pulseaudio")
    for f in "$MOD"/*.so; do specs+=("@loader_path/../../Frameworks=$f"); done
    "$HERE/bundle-dylibs.py" "$APP/Contents/Frameworks" "${specs[@]}"
else
    echo "AVISO: sin pulseaudio en DEPS_PREFIX: la app saldra sin sonido"
fi
# USB (#141): servicio qvd-usbipd (LaunchDaemon que registra el cliente con SMAppService). Apagado por defecto;
# con QVD_ENABLE_USB_MACOS=1 se compila y se mete en la app (build-usbipd.sh). Sin el, el cliente no ofrece USB.
if [ "${QVD_ENABLE_USB_MACOS:-0}" = 1 ]; then
    "$HERE/build-usbipd.sh" "$APP" "$WORK/usbipd"
fi
# licencias de las bibliotecas de DEPS_PREFIX (build-deps.sh)
mkdir -p "$APP/Contents/Resources/licencias"; cp "$DEPS_PREFIX/share/licencias/"* "$APP/Contents/Resources/licencias/"
# las dylibs que ya no pide nadie (p. ej. las de los plugins quitados) fuera
"$HERE/bundle-dylibs.py" --prune "$APP"
# rutas de busqueda (rpath) absolutas (Homebrew, DEPS_PREFIX) heredadas por las dylibs o los modulos: fuera
for f in "$APP/Contents/MacOS/pulseaudio" "$APP"/Contents/PlugIns/pulseaudio-modules/*.so "$APP"/Contents/Frameworks/*.dylib; do
    [ -f "$f" ] || continue
    otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}' | { grep '^/' || true; } | while read -r rp; do
        install_name_tool -delete_rpath "$rp" "$f"
    done
done
xattr -cr "$APP"   # codesign rechaza xattr/resource forks (carpetas sincronizadas con iCloud)
# Hardened runtime solo con Developer ID: con firma ad-hoc la validacion de librerias
# rechaza los frameworks de Qt ("different Team IDs").
if [ "$SIGN_ID" = "-" ]; then
    codesign --force --deep -s - "$APP"
else
    codesign --force --deep --options runtime --timestamp -s "$SIGN_ID" "$APP"
fi
# El servicio USB con su identificador propio (lo comprueba el cliente) y sin entitlements
if [ -f "$APP/Contents/MacOS/qvd-usbipd" ]; then
    opts=(); [ "$SIGN_ID" = "-" ] || opts=(--options runtime --timestamp)
    codesign --force ${opts[@]+"${opts[@]}"} -s "$SIGN_ID" -i com.theqvd.client.usb "$APP/Contents/MacOS/qvd-usbipd"
fi
if [ "$SIGN_ID" != "-" ]; then
    # Microfono con hardened runtime: entitlement en pulseaudio y en la app principal, porque TCC lo atribuye al
    # proceso responsable (com.theqvd.client), no a pulseaudio. La app la ultima y sin --deep (no pisa pulseaudio).
    AUDIO_ENT="$WORK/audio-input.entitlements"
    printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
        '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
        '<plist version="1.0"><dict><key>com.apple.security.device.audio-input</key><true/></dict></plist>' > "$AUDIO_ENT"
    [ -f "$APP/Contents/MacOS/pulseaudio" ] && codesign --force --options runtime --timestamp \
        --entitlements "$AUDIO_ENT" -s "$SIGN_ID" "$APP/Contents/MacOS/pulseaudio"
    codesign --force --options runtime --timestamp --entitlements "$AUDIO_ENT" -s "$SIGN_ID" "$APP"
elif [ -f "$APP/Contents/MacOS/qvd-usbipd" ]; then
    codesign --force -s - "$APP"   # otra vez el sello de la app tras firmar el servicio
fi
codesign --verify --deep --strict -v "$APP"
bad=0
while IFS= read -r f; do
    if file "$f" | grep -q Mach-O; then
        id=$(otool -D "$f" | tail -n +2)   # el install name propio no es una dependencia
        otool -L "$f" | tail -n +2 | awk '{print $1}' | grep -vxF "${id:-@none@}" | grep -vE '^(@executable_path|@rpath|@loader_path|/usr/lib/|/System/)' && { echo "dependencia externa en $f"; bad=1; }
    fi
done < <(find "$APP" -type f)
# version minima de macOS: ningun Mach-O por encima del objetivo
while IFS= read -r f; do
    file "$f" | grep -q Mach-O || continue
    m=$(otool -l "$f" | awk '/LC_BUILD_VERSION/{b=1} b&&/minos/{print $2; exit}')
    min=$MACOSX_DEPLOYMENT_TARGET
    case "${f#$APP/}" in   # servicio USB: 13.3 por std::format (build-usbipd.sh); sin el, la app va igual
        Contents/MacOS/qvd-usbipd|Contents/Frameworks/libusbipdcpp.dylib|Contents/Frameworks/libusbipdcpp_libusb.dylib)
            [ "$(printf '%s\n13.3\n' "$min" | sort -V | tail -1)" = 13.3 ] && min=13.3 ;;
    esac
    [ "$(printf '%s\n%s\n' "${m:-0}" "$min" | sort -V | tail -1)" = "$min" ] ||
        { echo "minos ${m} > $min: ${f#$APP/}"; bad=1; }
done < <(find "$APP" -type f)
[ $bad = 0 ] || { echo "ERROR: el bundle no vale para macOS $MACOSX_DEPLOYMENT_TARGET o tiene dependencias externas"; exit 1; }
echo "OK: $APP (macOS >= $MACOSX_DEPLOYMENT_TARGET)"
