#!/bin/bash
# Compila el servidor X propio de QVD Client (xorg-server rama hw/xquartz, licencia MIT/X11 + APSL
# en partes de Apple) y prepara en $OUT:
#   QVD X Server.app/   (X11.bin + Info.plist + nibs; se instala en QVD_Client.app/Contents/Helpers)
#   bin/{xkbcomp,xauth} (de DEPS_PREFIX, build-deps.sh) y bin/quartz-wm (compilado con parche, build-quartz-wm.sh)
#   xkb/  fonts/misc/   (datos; van a Contents/Resources)
# Las dylibs (de DEPS_PREFIX) las copia build-portable.sh (bundle-dylibs.py) y reescribe sus rutas.
# Fuentes: $QVD_GIT_BASE/qvd-xorg-server (rama con el parche de QVD ya aplicado), quartz-wm en
#   build-quartz-wm.sh y fuentes misc de deps.lock (font-misc-misc, font-cursor-misc), compiladas aqui.
# Uso: OUT=<dir> DEPS_PREFIX=<prefijo de build-deps.sh> [XSERVER_SRC=<clon local>] [DEPS_CACHE=<dir con tarballs>] [QVD_SRC_MIRROR=<url>] \
#        ./build-xserver.sh [directorio_de_trabajo]      (no usa sudo; nada fuera de $OUT y el trabajo)
# Bibliotecas: DEPS_PREFIX (pixman libxfont2 libapplewm libx11 libxau libxfixes..., para macOS 13.0).
# Herramientas y datos de Homebrew (no se enlazan): meson ninja xorgproto xtrans font-util util-macros
#   xkeyboard-config (datos xkb) autoconf automake bdftopcf mkfontscale
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); . "$HERE/fetch-src.sh"
WORK=${1:-$PWD/xserver-work}; mkdir -p "$WORK"; WORK=$(cd "$WORK" && pwd)
: "${DEPS_PREFIX:?prefijo de build-deps.sh}"; : "${OUT:?directorio de salida}"; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
BREW=${HOMEBREW_PREFIX:-/opt/homebrew}
# xorg-server 21.1.26 + parche xquartz (modo directo sin launchd; Cmd+H con LSUIElement), ya en la rama
XSERVER_COMMIT=5387ca21ffb41d5549b4d5abc179bd6e65cc708b
SRC="$WORK/src"; rm -rf "$WORK/build" "$WORK/stage"
qvd_git_src qvd-xorg-server qindel/21.1.26-xquartz-v2 "$XSERVER_COMMIT" "$SRC" "${XSERVER_SRC:-}"
# Sin glx/glamor/xorg/xvfb: NX usa render por software. Prefijo ficticio: todas las rutas reales
# (xkb, fuentes, xkbcomp) se pasan en tiempo de ejecucion (-xkbdir, -fp, QVD_XKB_BINDIR).
qvd_pkgconfig "$DEPS_PREFIX"
meson setup "$WORK/build" "$SRC" --prefix=/opt/qvdx --buildtype=release \
    -Dxquartz=true -Dxorg=false -Dxvfb=false -Dxephyr=false -Dxnest=false -Dxwin=false \
    -Dglx=false -Dglamor=false -Dsecure-rpc=false -Dxdmcp=false -Dxdm-auth-1=false \
    -Dlisten_tcp=false -Dbundle-id-prefix=com.qindel.qvd -Dapple-application-name="QVD X Server" \
    -Dapple-applications-dir=Applications \
    -Dc_args="$QVD_MIN -I$DEPS_PREFIX/include" -Dobjc_args="$QVD_MIN -I$DEPS_PREFIX/include" \
    -Dc_link_args="$QVD_MIN -L$DEPS_PREFIX/lib" -Dobjc_link_args="$QVD_MIN -L$DEPS_PREFIX/lib" >/dev/null
ninja -C "$WORK/build"
DESTDIR="$WORK/stage" ninja -C "$WORK/build" install >/dev/null || true   # el script chown del bundle puede quejarse
APP="$OUT/QVD X Server.app"; rm -rf "$APP" "$OUT/bin" "$OUT/xkb" "$OUT/fonts"
cp -R "$WORK/stage/opt/qvdx/Applications/QVD X Server.app" "$APP"
rm -f "$APP/Contents/MacOS/X11" "$APP/Contents/MacOS/X11.sh"
cp "$HERE/xserver/defaults.plist" "$APP/Contents/Resources/defaults.plist"
P="$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleExecutable X11.bin" "$P"
/usr/libexec/PlistBuddy -c "Add :LSUIElement bool true" "$P"      # sin icono propio en el Dock: la cara es QVD
/usr/libexec/PlistBuddy -c "Add :LSMinimumSystemVersion string $MACOSX_DEPLOYMENT_TARGET" "$P"
# helpers (build-deps.sh)
mkdir -p "$OUT/bin"
for b in xkbcomp xauth; do cp "$DEPS_PREFIX/bin/$b" "$OUT/bin/$b"; chmod u+w "$OUT/bin/$b"; done
OUT="$OUT" "$HERE/build-quartz-wm.sh" "$WORK/quartz-wm"      # quartz-wm propio, con el parche de QVD
# datos xkb y fuentes minimas (el servidor exige poder abrir "fixed" y "cursor")
mkdir -p "$OUT/xkb" "$OUT/fonts/misc"
cp -RL "$BREW/opt/xkeyboard-config/share/X11/xkb/." "$OUT/xkb/"
# Fuentes: font-misc-misc y font-cursor-misc de deps.lock, compiladas aqui (bdftopcf + mkfontscale de Homebrew)
FB="$WORK/fonts-build"; rm -rf "$FB"; mkdir -p "$FB"
for d in font-misc-misc font-cursor-misc; do
    t=$(qvd_dep "$d" "$FB/tar"); mkdir -p "$FB/$d"; tar xf "$t" -C "$FB/$d" --strip-components=1
    ( cd "$FB/$d" && ./configure --prefix="$FB/root" --with-fontrootdir="$FB/root/fonts" >/dev/null &&
      make -j"$(sysctl -n hw.ncpu)" >/dev/null 2>&1 && make install >/dev/null 2>&1 )
    mkdir -p "$OUT/licencias"; cp "$FB/$d/COPYING" "$OUT/licencias/$d-COPYING"
done
FONTSRC="$FB/root/fonts/misc"
for f in 6x13 6x13B 6x13O 6x12 7x13 7x13B 8x13 8x13B 9x15 9x15B 10x20; do
    [ -f "$FONTSRC/$f-ISO8859-1.pcf.gz" ] && cp "$FONTSRC/$f-ISO8859-1.pcf.gz" "$OUT/fonts/misc/"
done
cp "$FONTSRC/cursor.pcf.gz" "$OUT/fonts/misc/"
# fonts.dir (formato: numero de entradas + "fichero nombre-XLFD") filtrado a lo copiado
( cd "$OUT/fonts/misc" && awk 'NR==FNR{ok[$1]=1;next} ($1 in ok)' <(ls *.pcf.gz) "$FONTSRC/fonts.dir" > .entries
  { wc -l < .entries | tr -d ' '; cat .entries; } > fonts.dir; rm .entries )
echo "fixed -misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1" > "$OUT/fonts/misc/fonts.alias"
mkdir -p "$OUT/licencias"; cp "$SRC/COPYING" "$OUT/licencias/xorg-server-COPYING"
echo "OK: $OUT"; du -sh "$OUT"
