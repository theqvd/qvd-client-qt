#!/bin/bash
# Compila el servicio de redireccion USB qvd-usbipd (#141, qtclient/privileged/macos-usbipd) y lo mete en una app
# ya montada:
#   Contents/MacOS/qvd-usbipd
#   Contents/Library/LaunchDaemons/com.theqvd.client.usb.plist   (lo registra el cliente con SMAppService)
#   Contents/Frameworks/libusbipdcpp*.dylib (LGPL-3.0, dinamica) + libusb, spdlog, fmt de DEPS_PREFIX
#   Contents/Resources/licencias/usbipdcpp-LICENSE y las de libusb, fmt, spdlog y asio (DEPS_PREFIX/share/licencias-usb)
# No firma: lo hace build-portable.sh (o sign-notarize.sh) al final, con el identificador del servicio.
# Uso: DEPS_PREFIX=<prefijo> [USBIPDCPP_SRC=<clon local>] ./build-usbipd.sh <App.app> [trabajo]
#   usbipdcpp sale de la rama qvd-adopt-fd fijada abajo: de USBIPDCPP_SRC (clon local) o de $QVD_GIT_BASE/usbipdcpp.
#   QVD_USBIPD_CMAKE_ARGS: opciones extra de CMake (p. ej. -DQVD_USBIPD_APP_BUNDLE_ID=... para una app de prueba).
#   Los identificadores de desarrollo van DESPUES de QVD_USBIPD_CMAKE_ARGS y se vacian en cada llamada: ni la cache
#   de CMake ni una QVD_USBIPD_CMAKE_ARGS heredada reactivan el modo de desarrollo. La unica forma de activarlo es
#   QVD_USB_DEV_SIGNING=1 (build-portable.sh, solo con firma ad-hoc).
# DEPS_PREFIX tiene que tener libusb-1.0, spdlog, fmt y asio (build-deps.sh, filas de deps.lock).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); SRC="$HERE/../../qtclient/privileged/macos-usbipd"; . "$HERE/fetch-src.sh"
APP=${1:?ruta a la app}; APP=$(cd "$APP" && pwd)
: "${DEPS_PREFIX:?prefijo con libusb, spdlog, fmt y asio}"; export DEPS_PREFIX
WORK=${2:-$PWD/build-usbipd}; mkdir -p "$WORK"; WORK=$(cd "$WORK" && pwd)
USBIPDCPP_COMMIT=3cfafd0d894ae043d690a3fb3390bb18d13a6aa5   # d80f55c + Server::adopt_connection + control transfers validados
qvd_git_src usbipdcpp qvd-adopt-fd "$USBIPDCPP_COMMIT" "$WORK/usbipdcpp" "${USBIPDCPP_SRC:-}"
qvd_pkgconfig "$DEPS_PREFIX"
# usbipdcpp usa std::format (C++23): la libc++ del sistema lo trae desde macOS 13.3. El servicio (y sus dylibs
# propias) sale para 13.3 aunque la app sea 13.0: en 13.0-13.2 el servicio no carga y el cliente queda sin USB.
QVD_USBIPD_MIN=13.3
[ "$(printf '%s\n%s\n' "$MACOSX_DEPLOYMENT_TARGET" "$QVD_USBIPD_MIN" | sort -V | tail -1)" = "$QVD_USBIPD_MIN" ] ||
    QVD_USBIPD_MIN=$MACOSX_DEPLOYMENT_TARGET
dev_args=(-DQVD_USBIPD_DEV_CLIENT_ID= -DQVD_USBIPD_DEV_SERVICE_ID=)
if [ "${QVD_USB_DEV_SIGNING:-0}" = 1 ]; then
    echo "AVISO: QVD_USB_DEV_SIGNING=1, qvd-usbipd de DESARROLLO (cliente reconocido solo por identificador): no distribuir"
    dev_args=(-DQVD_USBIPD_DEV_CLIENT_ID=com.theqvd.client -DQVD_USBIPD_DEV_SERVICE_ID=com.theqvd.client.usb)
fi
# Requisito de firma: Developer ID. QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=1 (build-portable.sh, cuando firma con un
# certificado Apple Development) lo relaja a equipo + identificador, solo para pruebas.
if [ "${QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT:-0}" = 1 ]; then
    dev_args+=(-DQVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=ON)
else
    dev_args+=(-DQVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=OFF)
fi
# shellcheck disable=SC2086  # QVD_USBIPD_CMAKE_ARGS se parte en palabras a proposito
cmake -S "$SRC" -B "$WORK/b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$DEPS_PREFIX" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$QVD_USBIPD_MIN" -DUSBIPDCPP_SOURCE_DIR="$WORK/usbipdcpp" \
    ${QVD_USBIPD_CMAKE_ARGS:-} "${dev_args[@]}"
cmake --build "$WORK/b" -j"$(sysctl -n hw.ncpu)" --target qvd-usbipd
FW="$APP/Contents/Frameworks"; mkdir -p "$FW" "$APP/Contents/MacOS" "$APP/Contents/Library/LaunchDaemons"
cp "$WORK/b/qvd-usbipd" "$APP/Contents/MacOS/"; chmod u+w "$APP/Contents/MacOS/qvd-usbipd"
cp "$WORK/b/com.theqvd.client.usb.plist" "$APP/Contents/Library/LaunchDaemons/"
specs=("@executable_path/../Frameworks=$APP/Contents/MacOS/qvd-usbipd")
for n in libusbipdcpp.dylib libusbipdcpp_libusb.dylib; do
    cp "$WORK/b/usbipdcpp/$n" "$FW/$n"; chmod u+w "$FW/$n"; install_name_tool -id "@rpath/$n" "$FW/$n"
    specs+=("@loader_path=$FW/$n")
done
"$HERE/bundle-dylibs.py" "$FW" "${specs[@]}"
# rutas de busqueda absolutas del arbol de compilacion (build/, /usr/local/lib): fuera
for f in "$APP/Contents/MacOS/qvd-usbipd" "$FW/libusbipdcpp.dylib" "$FW/libusbipdcpp_libusb.dylib"; do
    otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}' | { grep '^/' || true; } | while read -r rp; do
        install_name_tool -delete_rpath "$rp" "$f"
    done
done
mkdir -p "$APP/Contents/Resources/licencias"; cp "$WORK/usbipdcpp/LICENSE" "$APP/Contents/Resources/licencias/usbipdcpp-LICENSE"
ls "$DEPS_PREFIX/share/licencias-usb/"libusb-* >/dev/null || { echo "ERROR: falta la licencia de libusb en DEPS_PREFIX"; exit 1; }
cp "$DEPS_PREFIX/share/licencias-usb/"* "$APP/Contents/Resources/licencias/"
plutil -lint "$APP/Contents/Library/LaunchDaemons/com.theqvd.client.usb.plist"
otool -L "$APP/Contents/MacOS/qvd-usbipd"
echo "OK: qvd-usbipd en $APP"
