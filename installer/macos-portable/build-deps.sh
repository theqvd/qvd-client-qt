#!/bin/bash
# Compila desde fuente, para macOS 13.0 (MACOSX_DEPLOYMENT_TARGET), las bibliotecas que van DENTRO de
# QVD_Client.app y no son Qt: X11 y compania, pixman, freetype/png/jpeg, glib/pcre2/zstd/md4c/libintl
# (dependencias de Qt 5 de Homebrew, que ya esta en 11.0), PulseAudio minimo con la compresion Opus de QVD (libopus)
# y xkbcomp/xauth.
# Las fuentes son las de deps.lock (fetch-dep.sh: DEPS_CACHE, espejo QVD_SRC_MIRROR o upstream; sha256 verificado).
# Resultado: <prefijo>/{lib,bin,include}; build-portable.sh lo usa con DEPS_PREFIX=<prefijo>.
# Uso: [DEPS_CACHE=<dir>] [QVD_SRC_MIRROR=<url>] ./build-deps.sh [prefijo]     (por defecto $PWD/deps-prefix)
# Rehacer un paquete: borrar <prefijo>/.hecho/<nombre>.
# Herramientas de compilacion (Homebrew; no se enlazan ni van en la app): cmake meson ninja pkgconf
#   autoconf automake libtool gettext (msgfmt) xorgproto xtrans util-macros xcb-proto libffi (glib)
#   libxt libsm libice (solo cabeceras para configurar libXmu; la app lleva libXmuu, que no los usa)
# Adelgazado respecto a Homebrew: freetype sin brotli/harfbuzz/bzip2; libsndfile sin FLAC/Ogg/Vorbis/Opus/MP3;
# PulseAudio sin glib/orc/soxr/openssl/dbus; glib sin tests ni introspection.
# PulseAudio lleva el parche patches/pulseaudio-17.0-qvd-opus.diff: sin el, el audio comprimido (compression=opus del
# tunel de la VM) no suena. Un prefijo anterior a ese parche se rehace borrando <prefijo>/.hecho/pulseaudio.
# Tambien libusb, fmt, spdlog y asio (solo las usa el servicio USB qvd-usbipd, #141).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); . "$HERE/fetch-src.sh"
PREFIX=${1:-$PWD/deps-prefix}; mkdir -p "$PREFIX"; PREFIX=$(cd "$PREFIX" && pwd)
WORK="$PREFIX.work"; mkdir -p "$WORK" "$PREFIX/.hecho"
BREW=${HOMEBREW_PREFIX:-/opt/homebrew}
# fetch-src.sh: MACOSX_DEPLOYMENT_TARGET (13.0 por defecto). Con -Werror=unguarded-availability-new las pruebas de
# configure/meson dan por inexistente lo que es posterior al objetivo (p. ej. pipe2, macOS 27: glib y PulseAudio lo
# usarian sin comprobar y fallarian en macOS 13), y cualquier uso sin guarda corta la compilacion.
MIN="$QVD_MIN -Werror=unguarded-availability-new"
export CFLAGS="-O2 $MIN" CXXFLAGS="-O2 $MIN" OBJCFLAGS="-O2 $MIN" LDFLAGS="$QVD_MIN -L$PREFIX/lib" CPPFLAGS="-I$PREFIX/include"
qvd_pkgconfig "$PREFIX"; export PKG_CONFIG_LIBDIR="$PKG_CONFIG_LIBDIR:$BREW/opt/libffi/lib/pkgconfig"   # libffi: solo glib (gobject no va en la app)
export ACLOCAL_PATH="$BREW/share/aclocal" PATH="$PREFIX/bin:$BREW/opt/gettext/bin:$PATH"
NCPU=$(sysctl -n hw.ncpu)
# zlib es la del sistema (/usr/lib/libz.1.dylib); el SDK no trae zlib.pc y libpng/freetype lo piden
mkdir -p "$PREFIX/lib/pkgconfig"
ZV=$(awk -F'"' '/#define ZLIB_VERSION /{print $2}' "$(xcrun --show-sdk-path)/usr/include/zlib.h")
printf 'Name: zlib\nDescription: zlib del sistema\nVersion: %s\nLibs: -lz\nCflags:\n' "$ZV" > "$PREFIX/lib/pkgconfig/zlib.pc"

src() {   # src <nombre-lock> -> descomprime en $WORK/<nombre> y entra
    local t; t=$(qvd_dep "$1" "$WORK/tar")
    rm -rf "$WORK/$1"; mkdir -p "$WORK/$1"; tar xf "$t" -C "$WORK/$1" --strip-components=1; cd "$WORK/$1"
}
done_() { touch "$PREFIX/.hecho/$1"; echo "== $1 OK"; }
need() { [ ! -e "$PREFIX/.hecho/$1" ]; }
auto() {  # auto <nombre> [args configure]
    local n=$1; shift; need "$n" || return 0; echo "== $n"
    ( src "$n"; [ -z "${PRE:-}" ] || eval "$PRE"; ./configure --prefix="$PREFIX" --disable-static --disable-dependency-tracking "$@" >"$WORK/$n.log" 2>&1 ||
        { tail -30 "$WORK/$n.log"; exit 1; }
      make -j"$NCPU" >>"$WORK/$n.log" 2>&1 && make install >>"$WORK/$n.log" 2>&1 || { tail -30 "$WORK/$n.log"; exit 1; } )
    done_ "$n"
}
mesonb() { # mesonb <nombre> [opciones meson]; PATCH: parches separados por ':'
    local n=$1; shift; need "$n" || return 0; echo "== $n"
    ( src "$n"; IFS=: read -r -a ps <<< "${PATCH:-}"
      for p in ${ps[@]+"${ps[@]}"}; do patch -p1 < "$p" >/dev/null || { echo "ERROR: parche $p"; exit 1; }; done
      [ -z "${PRE:-}" ] || eval "$PRE"
      meson setup build --prefix="$PREFIX" --libdir=lib --buildtype=release --wrap-mode=nodownload \
          -Dc_args="$MIN -I$PREFIX/include" -Dc_link_args="$QVD_MIN -L$PREFIX/lib" \
          -Dcpp_args="$MIN -I$PREFIX/include" -Dcpp_link_args="$QVD_MIN -L$PREFIX/lib" -Dobjc_args="$MIN -I$PREFIX/include" "$@" >"$WORK/$n.log" 2>&1 ||
          { tail -30 "$WORK/$n.log"; exit 1; }
      ninja -C build >>"$WORK/$n.log" 2>&1 && ninja -C build install >>"$WORK/$n.log" 2>&1 || { tail -30 "$WORK/$n.log"; exit 1; } )
    done_ "$n"
}
cmakeb() { # cmakeb <nombre> <subdir> [opciones cmake]
    local n=$1 sub=$2; shift 2; need "$n" || return 0; echo "== $n"
    ( src "$n"; cmake -S "$sub" -B build -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
          -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOSX_DEPLOYMENT_TARGET" \
          -DCMAKE_INSTALL_NAME_DIR="$PREFIX/lib" -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_FIND_FRAMEWORK=LAST "$@" >"$WORK/$n.log" 2>&1 ||
          { tail -30 "$WORK/$n.log"; exit 1; }
      cmake --build build -j"$NCPU" >>"$WORK/$n.log" 2>&1 && cmake --install build >>"$WORK/$n.log" 2>&1 || { tail -30 "$WORK/$n.log"; exit 1; } )
    done_ "$n"
}

# --- base (Qt 5 de Homebrew enlaza estas: mismas versiones y mismo sistema de construccion, por compatibilidad ABI)
cmakeb zstd build/cmake -DBUILD_SHARED_LIBS=ON -DZSTD_BUILD_STATIC=OFF -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF \
    -DZSTD_LEGACY_SUPPORT=ON -DZSTD_ZLIB_SUPPORT=OFF -DZSTD_LZMA_SUPPORT=OFF -DZSTD_LZ4_SUPPORT=OFF
auto pcre2 --enable-pcre2-16 --enable-jit
if need gettext; then   # solo libintl (gettext-runtime)
    echo "== gettext"
    ( src gettext; cd gettext-runtime
      ./configure --prefix="$PREFIX" --disable-static --disable-dependency-tracking --disable-java --disable-csharp \
          --disable-libasprintf --with-included-gettext --without-emacs >"$WORK/gettext.log" 2>&1 || { tail -30 "$WORK/gettext.log"; exit 1; }
      make -C intl -j"$NCPU" >>"$WORK/gettext.log" 2>&1 && make -C intl install >>"$WORK/gettext.log" 2>&1 || { tail -30 "$WORK/gettext.log"; exit 1; } )
    done_ gettext
fi
# cc.has_function() de meson no mira la disponibilidad de las cabeceras: pipe2 (macOS 27) se daria por bueno
NOPIPE2="sed -i '' \"/^  'pipe2',\$/d\" meson.build"
PRE=$NOPIPE2 mesonb glib -Dtests=false -Dintrospection=disabled -Dman-pages=disabled -Ddocumentation=false -Dsysprof=disabled \
    -Dlibelf=disabled -Dnls=enabled -Dglib_debug=disabled
auto libpng --enable-static
# libjpeg (libjpeg.8): tambien estatica, la usa nxproxy
cmakeb jpeg-turbo . -DWITH_JPEG8=1 -DENABLE_STATIC=ON -DWITH_TURBOJPEG=OFF -DCMAKE_INSTALL_BINDIR=bin
cmakeb md4c . -DBUILD_MD2HTML_EXECUTABLE=OFF
# sin HVF: /usr/lib/libhvf.dylib solo existe en macOS recientes y se enlaza fuerte
ac_cv_header_hvf_Scaler_h=no auto freetype --with-brotli=no --with-harfbuzz=no --with-bzip2=no --with-png=yes --with-zlib=yes
# --- X11
auto libxau
auto libxdmcp
auto libxcb --disable-devel-docs --without-doxygen
auto libx11 --disable-specs --without-xmlto --without-fop --without-xsltproc --enable-ipv6
auto libxext --disable-specs --without-xmlto --without-fop
auto libxrender
auto libxfixes
auto libxrandr
auto libxinerama
mesonb libxkbfile
auto libfontenc
auto libxfont2 --disable-devel-docs --without-fop --without-xmlto
# como Homebrew: cabeceras de HIServices desde el SDK, no del sistema en vivo (arreglado en libapplewm > 1.4.1)
SDK=$(xcrun --show-sdk-path)
PRE="sed -i '' 's/-F/-iframeworkwithsysroot /' src/Makefile.in" auto libapplewm --with-sysroot="$SDK"
if need libxmu; then   # configure de libXmu pide libXt: se le dan solo sus cabeceras (Homebrew) y se instala solo libXmuu (no usa Xt)
    echo "== libxmu"
    ( src libxmu
      XMU_CFLAGS="-I$PREFIX/include -I$BREW/opt/xorgproto/include -I$BREW/opt/libxt/include -I$BREW/opt/libsm/include -I$BREW/opt/libice/include" \
      XMU_LIBS="-L$PREFIX/lib -lXext -lX11" ./configure --prefix="$PREFIX" --disable-static --disable-dependency-tracking --disable-docs --without-xmlto --without-fop \
          >"$WORK/libxmu.log" 2>&1 || { tail -30 "$WORK/libxmu.log"; exit 1; }
      make -C include install >>"$WORK/libxmu.log" 2>&1
      make -C src -j"$NCPU" libXmuu.la >>"$WORK/libxmu.log" 2>&1 && make -C src install-libLTLIBRARIES lib_LTLIBRARIES=libXmuu.la >>"$WORK/libxmu.log" 2>&1 &&
      make install-pkgconfigDATA pkgconfig_DATA=xmuu.pc >>"$WORK/libxmu.log" 2>&1 || { tail -30 "$WORK/libxmu.log"; exit 1; } )
    done_ libxmu
fi
mesonb pixman -Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled -Dopenmp=disabled
auto xkbcomp
auto xauth --disable-unit-tests
# --- PulseAudio minimo (parche de Homebrew para macOS y compresion Opus de QVD en patches/)
cmakeb libsndfile . -DBUILD_SHARED_LIBS=ON -DENABLE_EXTERNAL_LIBS=OFF -DENABLE_MPEG=OFF -DBUILD_PROGRAMS=OFF \
    -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF -DENABLE_CPACK=OFF -DINSTALL_MANPAGES=OFF -DBUILD_REGTEST=OFF
if need libtool; then   # solo libltdl
    echo "== libtool"
    ( src libtool; cd libltdl
      ./configure --prefix="$PREFIX" --disable-static --enable-ltdl-install >"$WORK/libtool.log" 2>&1 &&
      make -j"$NCPU" >>"$WORK/libtool.log" 2>&1 && make install >>"$WORK/libtool.log" 2>&1 || { tail -30 "$WORK/libtool.log"; exit 1; } )
    done_ libtool
fi
auto speexdsp --disable-examples
auto opus --disable-doc --disable-extra-programs
PRE=$NOPIPE2 PATCH="$HERE/patches/pulseaudio-17.0-c1990dd0-macos.diff:$HERE/patches/pulseaudio-17.0-qvd-opus.diff" mesonb pulseaudio \
    -Ddaemon=true -Dclient=true -Ddoxygen=false -Dman=false -Dtests=false -Ddatabase=simple \
    -Dstream-restore-clear-old-devices=true -Dlocalstatedir=/var -Dbashcompletiondir=no -Dzshcompletiondir=no \
    -Dalsa=disabled -Dasyncns=disabled -Davahi=disabled -Dbluez5=disabled -Ddbus=disabled -Delogind=disabled \
    -Dfftw=disabled -Dglib=disabled -Dgsettings=disabled -Dgstreamer=disabled -Dgtk=disabled -Djack=disabled \
    -Dlirc=disabled -Dopenssl=disabled -Dorc=disabled -Doss-output=disabled -Dsamplerate=disabled -Dsoxr=disabled \
    -Dspeex=enabled -Dopus=enabled -Dsystemd=disabled -Dtcpwrap=disabled -Dudev=disabled -Dvalgrind=disabled -Dx11=disabled \
    -Dwebrtc-aec=disabled -Dconsolekit=disabled
# --- USB (#141): solo para el servicio qvd-usbipd (build-usbipd.sh, QVD_ENABLE_USB_MACOS=1). usbipdcpp no esta aqui:
# sale de su repo git (rama qvd-adopt-fd) y se compila con el servicio.
# pipe2 es de macOS 27: configure lo da por bueno (prueba de enlace) y romperia en macOS 13
ac_cv_func_pipe2=no auto libusb --disable-examples-build --disable-tests-build
cmakeb fmt . -DBUILD_SHARED_LIBS=ON -DFMT_DOC=OFF -DFMT_TEST=OFF -DFMT_INSTALL=ON
cmakeb spdlog . -DSPDLOG_BUILD_SHARED=ON -DSPDLOG_FMT_EXTERNAL=ON -DSPDLOG_BUILD_EXAMPLE=OFF -DSPDLOG_BUILD_TESTS=OFF \
    -DSPDLOG_BUILD_BENCH=OFF
auto asio --without-boost   # solo cabeceras y asio.pc
# licencias de lo que va en la app (build-portable.sh las copia a Resources/licencias); las del servicio USB aparte,
# en licencias-usb (las copia build-usbipd.sh solo si el servicio va en la app)
USB_DEPS=' libusb fmt spdlog asio '
mkdir -p "$PREFIX/share/licencias" "$PREFIX/share/licencias-usb"
for d in "$WORK"/*/; do
    n=$(basename "$d"); [ "$n" = tar ] && continue
    dst="$PREFIX/share/licencias"; case "$USB_DEPS" in *" $n "*) dst="$PREFIX/share/licencias-usb";; esac
    for l in COPYING COPYING.LIB COPYING.LGPL LICENSE LICENSE.md LICENSE.txt LICENSE_1_0.txt LICENCE; do
        [ -f "$d/$l" ] && cp "$d/$l" "$dst/$n-$l"
    done
done
# comprobacion: nada por encima del objetivo
bad=0
while IFS= read -r f; do
    file "$f" | grep -q Mach-O || continue
    m=$(otool -l "$f" | awk '/LC_BUILD_VERSION/{b=1} b&&/minos/{print $2; exit}')
    [ "$(printf '%s\n%s\n' "$m" "$MACOSX_DEPLOYMENT_TARGET" | sort -V | tail -1)" = "$MACOSX_DEPLOYMENT_TARGET" ] || { echo "minos $m: $f"; bad=1; }
done < <(find "$PREFIX/lib" "$PREFIX/bin" -type f \( -name '*.dylib' -o -name '*.so' -o -perm -u+x \))
[ $bad = 0 ] || { echo "ERROR: hay Mach-O con minos > $MACOSX_DEPLOYMENT_TARGET"; exit 1; }
echo "OK: $PREFIX (minos <= $MACOSX_DEPLOYMENT_TARGET)"
