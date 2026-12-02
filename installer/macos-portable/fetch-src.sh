# Funciones comunes de las recetas (se cargan con "source"):
#   qvd_git_src <proyecto> <rama> <commit> <destino> [directorio_local]
#     Deja en <destino> un clon de $QVD_GIT_BASE/<proyecto> en <rama> y comprueba que HEAD es <commit>.
#     Con <directorio_local> (un clon ya hecho) no toca la red. Sin el, clona de QVD_GIT_BASE/<proyecto>.git
#     (base de los repositorios third-party de QVD; sin valor por defecto).
#   qvd_dep <nombre> <destino_dir>
#     Deja en <destino_dir> el tarball de deps.lock verificado con su sha256 (ver fetch-dep.sh).
qvd_git_src() {
    local proj=$1 branch=$2 commit=$3 dest=$4 local_src=${5:-}
    rm -rf "$dest"
    if [ -n "$local_src" ]; then
        git clone -q --branch "$branch" "$local_src" "$dest"
    else
        : "${QVD_GIT_BASE:?$proj: define QVD_GIT_BASE (base de los repositorios third-party) o pasa un clon local}"
        git clone -q --depth 1 --branch "$branch" "${QVD_GIT_BASE%/}/$proj.git" "$dest"
    fi
    local got; got=$(git -C "$dest" rev-parse HEAD)
    [ "$got" = "$commit" ] || { echo "ERROR: $proj@$branch esta en $got, la receta espera $commit" >&2; return 1; }
    echo "$proj: $got ($branch)"
}
qvd_dep() { "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/fetch-dep.sh" "$@"; }
# Version minima de macOS de todo lo que se compila (binarios propios y build-deps.sh). Comprobada por build-portable.sh.
export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-13.0}
QVD_MIN="-mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET"
# pkg-config de las recetas: el prefijo de build-deps.sh y solo las .pc de herramientas de Homebrew (protocolos,
# macros), nunca las de sus bibliotecas (saldrian con la minima de macOS del Mac de Homebrew)
qvd_pkgconfig() {   # qvd_pkgconfig <prefijo>
    local b=${HOMEBREW_PREFIX:-/opt/homebrew} p d="$1/lib/pkgconfig:$1/share/pkgconfig"
    for p in xorgproto xtrans util-macros xcb-proto font-util; do d="$d:$b/opt/$p/share/pkgconfig:$b/opt/$p/lib/pkgconfig"; done
    export PKG_CONFIG_LIBDIR="$d"; unset PKG_CONFIG_PATH
}
