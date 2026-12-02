#!/bin/bash
# Uso: ./fetch-dep.sh <nombre_en_deps.lock> <directorio_destino>
# Deja en el destino el tarball fuente de la fila de deps.lock y comprueba su sha256. Orden de busqueda:
#   1. $DEPS_CACHE/<fichero>  (directorio con los tarballs ya bajados, con el nombre del espejo o el de upstream)
#   2. $QVD_SRC_MIRROR/<ruta_espejo>  si se define QVD_SRC_MIRROR (espejo opcional de los tarballs; si exige
#      credenciales: QVD_SRC_MIRROR_TOKEN y, si hace falta, QVD_SRC_MIRROR_CERT y QVD_SRC_MIRROR_KEY)
#   3. url_upstream (descarga publica)
# En los tres casos el sha256 es el del tarball upstream. Imprime en stdout la ruta del tarball verificado.
set -euo pipefail
name=$1; dest=$2; mkdir -p "$dest"
HERE=$(cd "$(dirname "$0")" && pwd)
row=$(awk -F'\t' -v n="$name" '$1==n && NR>1' "$HERE/deps.lock")
[ -n "$row" ] || { echo "no hay fila '$name' en deps.lock" >&2; exit 1; }
upstream=$(echo "$row" | cut -f3); mirror=$(echo "$row" | cut -f4); sha=$(echo "$row" | cut -f5)
read -r -a parts <<< "$mirror"            # ruta_espejo: una ruta, o varias partes (cat en orden)
f=$(basename "${parts[0]%.part[0-9]*}"); up=$(basename "$upstream")
if [ -n "${DEPS_CACHE:-}" ] && [ -f "$DEPS_CACHE/$f" ]; then
    cp "$DEPS_CACHE/$f" "$dest/$f"
elif [ -n "${DEPS_CACHE:-}" ] && [ -f "$DEPS_CACHE/$up" ]; then
    cp "$DEPS_CACHE/$up" "$dest/$f"
elif [ -n "${QVD_SRC_MIRROR:-}" ]; then
    auth=(); [ -z "${QVD_SRC_MIRROR_TOKEN:-}" ] || auth=(-H "PRIVATE-TOKEN: $QVD_SRC_MIRROR_TOKEN")
    [ -z "${QVD_SRC_MIRROR_CERT:-}" ] || auth+=(--cert "$QVD_SRC_MIRROR_CERT" --key "${QVD_SRC_MIRROR_KEY:?}")
    : > "$dest/$f"
    for p in "${parts[@]}"; do curl -sSfL ${auth[@]+"${auth[@]}"} "${QVD_SRC_MIRROR%/}/$p" >> "$dest/$f"; done
else
    curl -sSfL -o "$dest/$f" "$upstream"
fi
echo "$sha  $dest/$f" | shasum -a 256 -c - >&2
echo "$dest/$f"
