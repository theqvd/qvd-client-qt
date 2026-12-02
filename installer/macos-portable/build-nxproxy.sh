#!/bin/bash
# Compila nxproxy desde $QVD_GIT_BASE/qvd-nx-libs (rama qindel/macos = nx-libs 58d42b6 de Arctica +
# 4 parches de nxcomp, ya aplicados) para macOS, con libXcomp, libjpeg y libpng enlazadas estaticamente.
# Resultado: $OUT/nxproxy
# Uso: OUT=/ruta/salida DEPS_PREFIX=<prefijo de build-deps.sh> [NXLIBS_SRC=<clon local>] ./build-nxproxy.sh
# libjpeg.a y libpng16.a salen de DEPS_PREFIX (compiladas para MACOSX_DEPLOYMENT_TARGET, 13.0).
# Requiere Homebrew (herramientas): autoconf automake libtool pkg-config
set -euo pipefail
unset PWD
HERE=$(cd "$(dirname "$0")" && pwd); . "$HERE/fetch-src.sh"
: "${OUT:?directorio de salida}"; : "${DEPS_PREFIX:?prefijo de build-deps.sh}"
COMMIT=f5d8f6c67319c3830b2db50fd2fc26e1f22db5d1
WORK=$(mktemp -d); PREFIX="$WORK/prefix"; HB=$DEPS_PREFIX
qvd_git_src qvd-nx-libs qindel/macos "$COMMIT" "$WORK/nx-libs" "${NXLIBS_SRC:-}"
cd "$WORK/nx-libs"
export CPPFLAGS="-I$HB/include -I${HOMEBREW_PREFIX:-/opt/homebrew}/opt/xorgproto/include" LDFLAGS="$QVD_MIN -L$HB/lib" CFLAGS="-O2 $QVD_MIN" CXXFLAGS="-O2 $QVD_MIN"
( cd nxcomp
  autoreconf -fi
  mv version version.orig.disabled 2>/dev/null || true   # colisiona con <version> de libc++ en APFS
  ./configure --prefix="$PREFIX" --disable-shared
  make -j"$(sysctl -n hw.ncpu)" && make install )
( cd nxproxy
  autoreconf -fi
  CPPFLAGS="-I$PREFIX/include/nx -I$HB/include" ./configure --prefix="$PREFIX"
  make -C src nxproxy-Main.o )
mkdir -p "$OUT"
clang++ $QVD_MIN -o "$OUT/nxproxy" nxproxy/src/nxproxy-Main.o "$PREFIX/lib/libXcomp.a" \
    "$HB/lib/libjpeg.a" "$HB/lib/libpng16.a" -lz -lpthread
otool -L "$OUT/nxproxy"
