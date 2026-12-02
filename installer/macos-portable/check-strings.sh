#!/bin/bash
# Busca en los BYTES de todos los ficheros de un bundle (o directorio) cadenas que no deben publicarse: rutas de
# usuario, usuarios, hosts internos y nombre del Mac. Sale con 1 si encuentra algo. Los falsos positivos conocidos
# se ven en el contexto (ver -c). Uso: ./check-strings.sh <QVD_Client.app> [extra_regex ...]
set -u
T=${1:?ruta del .app}; shift
HOST=$( (scutil --get LocalHostName; scutil --get ComputerName; hostname) 2>/dev/null | sort -u | paste -sd'|' -)
PATS=('/Users/[^S/ ][^/ ]*' '/home/[a-z]' 'arantuna' 'angel@' '[A-Za-z0-9_.-]+@qindel\.com' 'gitlab[-.]?qindel' 'cloud\.qindel' 'int\.qindel' '\.int\.' 'qvd-client-qt-macos' 'deps-prefix' '[^A-Za-z]nito[^A-Za-z]' 'cvillegas' 'narenas' 'huitron' 'lebron' "$@")
[ -z "$HOST" ] || PATS+=("$HOST")
rc=0
for p in "${PATS[@]}"; do
    f=$(grep -rlaE -- "$p" "$T" 2>/dev/null); n=$(printf '%s' "$f" | grep -c . || true)
    echo "== $p : $n ficheros"
    [ "$n" = 0 ] || { rc=1; printf '%s\n' "$f" | sed 's/^/   /'; }
done
exit $rc
