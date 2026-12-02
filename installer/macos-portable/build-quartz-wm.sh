#!/bin/bash
# Compila quartz-wm (gestor de ventanas de XQuartz, licencia APSL-2.0) desde $QVD_GIT_BASE/qvd-quartz-wm
# (commit babff9d7 de freedesktop + parche de minimizar de QVD, ya en la rama) y lo deja en $OUT/bin/quartz-wm.
# Uso: OUT=<dir> DEPS_PREFIX=<prefijo de build-deps.sh> [QUARTZWM_SRC=<clon local>] ./build-quartz-wm.sh [directorio_de_trabajo]
# Bibliotecas (libapplewm pixman libxinerama libxrandr libxext libx11) de DEPS_PREFIX; herramientas de Homebrew:
# autoconf automake libtool util-macros
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); . "$HERE/fetch-src.sh"
WORK=${1:-$PWD/quartz-wm-work}; mkdir -p "$WORK"; WORK=$(cd "$WORK" && pwd)
: "${DEPS_PREFIX:?prefijo de build-deps.sh}"; : "${OUT:?directorio de salida}"; mkdir -p "$OUT/bin"; OUT=$(cd "$OUT" && pwd)
BREW=${HOMEBREW_PREFIX:-/opt/homebrew}
COMMIT=87dd98d5152fabf67483db0369edff2b9fb5ce67
SRC="$WORK/src"
qvd_git_src qvd-quartz-wm qindel/1.3.2-qvd "$COMMIT" "$SRC" "${QUARTZWM_SRC:-}"
qvd_pkgconfig "$DEPS_PREFIX"; export ACLOCAL_PATH="$BREW/share/aclocal" CFLAGS="-O2 $QVD_MIN" OBJCFLAGS="-O2 $QVD_MIN" LDFLAGS="$QVD_MIN"
( cd "$SRC" && autoreconf -i >/dev/null 2>&1 && ./configure --with-bundle-id-prefix=com.qindel.qvd --prefix=/opt/qvdx >/dev/null && make -j"$(sysctl -n hw.ncpu)" >/dev/null )
cp "$SRC/src/quartz-wm" "$OUT/bin/quartz-wm"; chmod u+w "$OUT/bin/quartz-wm"
mkdir -p "$OUT/licencias"; cp "$SRC/COPYING" "$OUT/licencias/quartz-wm-COPYING"
echo "OK: $OUT/bin/quartz-wm"
