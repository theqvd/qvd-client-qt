#!/bin/bash
# Compila de principio a fin QVD_Client.app (deps, nxproxy, servidor X, app) con TODAS las rutas bajo un prefijo
# neutro, para que ninguna ruta embebida en los binarios dependa del usuario ni del arbol git de quien compila.
# Uso: [QVD_BUILD_ROOT=/Users/Shared/qvd-build] [DEPS_CACHE=<tarballs>] ./build-all.sh
# Disposicion de $QVD_BUILD_ROOT (escribible sin sudo):
#   deps-cache/   tarballs de deps.lock (o QINDEL_TOKEN en su lugar, ver fetch-dep.sh)
#   third-party/  clones de qvd-nx-libs, qvd-xorg-server, qvd-quartz-wm (o red, con QINDEL_GIT_BASE)
#   deps-prefix/  resultado de build-deps.sh   deps-prefix.work/  su trabajo
#   nx/ xs/ xs-work/ pw/   salidas y trabajo del resto de recetas;  tmp/  TMPDIR (mktemp)
# El fuente de este script debe estar tambien bajo $QVD_BUILD_ROOT (p. ej. $QVD_BUILD_ROOT/src) para que los
# __FILE__ y las rutas de depuracion no salgan del prefijo. Al terminar ejecuta check-strings.sh.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
R=${QVD_BUILD_ROOT:-/Users/Shared/qvd-build}; mkdir -p "$R/tmp"
case "$HERE" in "$R"/*) ;; *) echo "AVISO: $HERE no esta bajo $R; rutas del fuente pueden quedar en los binarios" >&2;; esac
export TMPDIR="$R/tmp"
export DEPS_CACHE=${DEPS_CACHE:-$R/deps-cache}
T=$R/third-party
[ -d "$T" ] || unset T
[ -z "${T:-}" ] || export QINDEL_GIT_BASE=${QINDEL_GIT_BASE:-file:///nonexistent}
"$HERE/check-deps.sh"
"$HERE/build-deps.sh" "$R/deps-prefix"
export DEPS_PREFIX=$R/deps-prefix
OUT=$R/nx NXLIBS_SRC=${T:+$T/qvd-nx-libs} "$HERE/build-nxproxy.sh"
OUT=$R/xs XSERVER_SRC=${T:+$T/qvd-xorg-server} QUARTZWM_SRC=${T:+$T/qvd-quartz-wm} "$HERE/build-xserver.sh" "$R/xs-work"
NXPROXY_BIN=$R/nx/nxproxy XSERVER_DIR=$R/xs "$HERE/build-portable.sh" "$R/pw"
"$HERE/check-strings.sh" "$R/pw/QVD_Client.app"
