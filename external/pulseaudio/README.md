# pulseaudio (Windows) — identificado

`pulseaudio.exe`/`pactl.exe`/`pacat.exe` vendorizados hoy son un build para
Windows de PulseAudio 14.2 (upstream `gitlab.freedesktop.org/pulseaudio/pulseaudio`)
producido con el mecanismo de build de
[pgaskin/pulseaudio-win32](https://github.com/pgaskin/pulseaudio-win32)
(MinGW cruzado vía Docker, no una compilación nativa MSVC).

El pin del `Dockerfile` de ese proyecto apunta al commit
`6329a2498eb038f8a9537888280a62b00a93f68e` de PulseAudio (tag `v14.2`) y no
se ha vuelto a actualizar desde el **2021-08-04** — coincide con la época
del instalador legado QVD 4.2.0 (2021) del que se recuperó el binario. Se
le aplican 4 parches propios (`patches/0001`-`0004`), lo que explica el
string de versión embebido en el binario: `pulseaudio 14.2-4-gcb9d1`.

No confirmado byte a byte (no se ha recompilado para comparar hash), pero
la coincidencia de fecha + número de parches + tag es fuerte.

## Para vendorizar de verdad (compilar en el pipeline)

No se copia el código completo de PulseAudio aquí (es un proyecto enorme) —
solo los 4 parches propios en `patches/`, que junto al `Dockerfile` de
pgaskin/pulseaudio-win32 (referenciado, no copiado) permiten reproducir el
build fijando el commit `6329a2498eb038f8a9537888280a62b00a93f68e`.
