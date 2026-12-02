#!/bin/bash
# Lo que aun sale de Homebrew y va en la app es Qt 5 (qt@5) y los datos xkb (xkeyboard-config): compara sus versiones
# instaladas con deps.lock y avisa. El resto de filas se compila desde fuente (build-deps.sh, recetas) con el sha256
# del lock. Solo lee (brew list --versions). Sale con 1 si hay diferencias o faltan formulas.
HERE=$(cd "$(dirname "$0")" && pwd)
BREW_ROWS='^(qt@5|xkeyboard-config)$'
rc=0
while IFS=$'\t' read -r name ver _; do
    [[ "$name" =~ $BREW_ROWS ]] || continue
    inst=$(brew list --versions "$name" 2>/dev/null | cut -d' ' -f2- | tr ' ' ',')
    if [ -z "$inst" ]; then echo "FALTA     $name (lock $ver)"; rc=1
    elif [[ ",$inst," == *",$ver,"* ]]; then :
    else echo "DIFIERE   $name: lock $ver, instalada $inst"; rc=1; fi
done < <(tail -n +2 "$HERE/deps.lock")
[ $rc = 0 ] && echo "OK: qt@5 y xkeyboard-config de Homebrew coinciden con deps.lock"
exit $rc
