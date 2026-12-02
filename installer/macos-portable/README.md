# Cliente QVD portable para macOS: recetas

Orden de construccion (sin sudo, nada fuera de los directorios de salida y trabajo):

```
DEPS_CACHE=<tarballs> ./build-deps.sh <prefijo>      # bibliotecas de la app desde fuente (deps.lock), macOS 13.0
export DEPS_PREFIX=<prefijo>
OUT=<dir_nx> ./build-nxproxy.sh                      # nxproxy
OUT=<dir_xs> ./build-xserver.sh [trabajo]            # QVD X Server.app, quartz-wm, xauth/xkbcomp, xkb, fuentes
NXPROXY_BIN=<dir_nx>/nxproxy XSERVER_DIR=<dir_xs> ./build-portable.sh [trabajo]   # QVD_Client.app firmada
./make-dmg.sh / ./sign-notarize.sh                   # distribucion (ver LEEME-firma.txt)
```

USB (#141, 5.2.0): con `QVD_ENABLE_USB_MACOS=1` (y `USBIPDCPP_SRC=<clon de usbipdcpp, rama qvd-adopt-fd>` o
`QVD_GIT_BASE`), `build-portable.sh` llama a `build-usbipd.sh`, que mete en la app el servicio `qvd-usbipd`
(`qtclient/privileged/macos-usbipd`) y su plist de LaunchDaemon; libusb, fmt, spdlog y asio salen de `build-deps.sh`.
El servicio necesita macOS 13.3 (std::format); la app sigue en 13.0 y en 13.0-13.2 no ofrece USB. El cliente registra
el servicio con SMAppService al activar la redireccion USB y el usuario lo permite una vez en Ajustes del Sistema >
General > Items de inicio. `QVD_USB_DEV_SIGNING=1` (solo pruebas con firma ad-hoc) hace que cliente y servicio se
reconozcan solo por el identificador de firma. Desinstalar: `QVD_Client --unregister-usb-service` antes de borrar la
app (lo hace el cask); si no, launchd conserva una entrada huerfana.

## Version minima: macOS 13.0 (Ventura), Apple silicon

`fetch-src.sh` fija `MACOSX_DEPLOYMENT_TARGET=13.0` (se puede cambiar en el entorno) y todas las recetas compilan
con `-mmacosx-version-min`/`CMAKE_OSX_DEPLOYMENT_TARGET`. Las dylibs de Homebrew salen para el macOS del Mac en que
se compilaron (26.0/27.0), por eso **todo lo que va en la app y no es Qt se compila desde fuente** con
`build-deps.sh` en un prefijo propio. Qt 5 de Homebrew ya esta en 11.0 y se queda; las dylibs que macdeployqt copia
para Qt (glib, gthread, pcre2-8/16, zstd, libintl, libpng, md4c, freetype, libjpeg) se sustituyen por las del
prefijo (mismas versiones y mismas versiones de compatibilidad). `build-portable.sh` falla si algun Mach-O del
bundle tiene `minos` posterior, si una dependencia queda fuera de la app o si una referencia `@rpath` no se resuelve.

Adelgazado: sin plugins Qt de TIFF/WebP; freetype sin brotli/harfbuzz/bzip2 ni HVF (libhvf solo existe en macOS
recientes); libsndfile sin FLAC/Ogg/Vorbis/Opus/MP3; PulseAudio sin glib/orc/soxr/openssl/dbus (con speexdsp y
libopus). Fuera de la app frente a la version anterior: brotli, flac, lame, libogg, libsoxr, libtiff, libvorbis,
mpg123, orc, webp, xz. glib y PulseAudio se configuran sin `pipe2` (macOS 27): `meson` lo daria por bueno.
PulseAudio lleva el parche de Homebrew para macOS (`patches/pulseaudio-17.0-c1990dd0-macos.diff`, sha256 46505b7f...)
y la compresion Opus de QVD (`patches/pulseaudio-17.0-qvd-opus.diff`): porte a 17.0 de la rama `opus-extraopts-v14.2`
(cb9d153c) de `third-party/pulseaudio`, la del cliente Windows. En macOS el audio de la sesion es siempre el comprimido
(`compression=opus` en el tunel de la VM): sin ese parche el tunel se queda colgado y no suena nada. Un prefijo de
`build-deps.sh` anterior al parche se rehace con `rm <prefijo>/.hecho/pulseaudio`.

Arranque del audio (#6): con audio comprimido el cliente macOS arranca su PulseAudio y espera a que escuche en el
puerto de audio (63731) antes de lanzar nxproxy; la VM abre el tunel al empezar la sesion y no reintenta. Linux y
Windows siguen arrancandolo desde el canal esclavo, como antes.

## Fuentes de terceros (repositorios third-party de QVD)

Las recetas clonan `$QVD_GIT_BASE/<proyecto>.git`: `QVD_GIT_BASE` es la base de los repositorios third-party de QVD
(sin valor por defecto; sin ella hay que pasar un clon local, ver abajo).
Las recetas clonan la rama indicada y **comprueban que HEAD es el commit fijado en la receta**; si no, abortan.

| Receta | Proyecto | Rama | Commit fijado | Contenido |
|---|---|---|---|---|
| build-xserver.sh | qvd-xorg-server | `qindel/21.1.26-xquartz-v2` | 5387ca21 | etiqueta xorg-server-21.1.26 + parche xquartz sin launchd + Cmd+H en app LSUIElement |
| build-quartz-wm.sh | qvd-quartz-wm | `qindel/1.3.2-qvd` | 87dd98d5 | quartz-wm babff9d7 + parche de minimizar |
| build-nxproxy.sh | qvd-nx-libs | `qindel/macos` | f5d8f6c6 | nx-libs 58d42b6 + 4 parches de nxcomp |

Para usar un clon ya hecho (sin red): `XSERVER_SRC=`, `QUARTZWM_SRC=`, `NXLIBS_SRC=` apuntan al directorio del clon
(la receta lo clona de nuevo en su directorio de trabajo; el original no se toca). Cambiar de commit = cambiar la
constante de la receta en el mismo commit que la rama avance.

Los parches que antes estaban en `xserver/*.patch` se **han borrado**: ya son commits de las ramas anteriores
(la historia de este repositorio los conserva) y mantener una segunda copia solo permitiria que divergieran.
Los parches de nxcomp del tap `homebrew-qvd` siguen en el tap (la formula `qvd-client.rb` aun los aplica).

## deps.lock: dependencias de terceros

`deps.lock` es una copia de `qvd-macos-deps/deps.lock` (TSV: nombre, version, url_upstream, ruta_espejo, sha256,
licencia, usado_por, estado). Es el inventario de lo que acaba dentro de la app; `sha256` es el del tarball upstream.
Sin mas, `fetch-dep.sh` baja de `url_upstream`. Con `QVD_SRC_MIRROR` baja de un espejo propio, en `<espejo>/<ruta_espejo>`
(`<nombre>/<version>/<nombre>-<version>-src.<ext>`); si el espejo pide credenciales, `QVD_SRC_MIRROR_TOKEN` y, si hace
falta, `QVD_SRC_MIRROR_CERT`/`QVD_SRC_MIRROR_KEY`. En todos los casos comprueba el sha256 del lock.

```
./fetch-dep.sh font-misc-misc /ruta/destino                                                # upstream, verifica sha256
QVD_SRC_MIRROR=<url> [QVD_SRC_MIRROR_TOKEN=...] ./fetch-dep.sh font-misc-misc /ruta/destino      # espejo propio
DEPS_CACHE=/ruta/con/tarballs ./fetch-dep.sh font-misc-misc /ruta/destino                          # usa tarballs ya bajados
```

`fetch-dep.sh` imprime la ruta del tarball verificado. En el espejo Qt 5 va en 7 partes (el registro rechaza ficheros grandes): `fetch-dep.sh` las concatena en orden.
`build-deps.sh` y `build-xserver.sh` compilan desde el lock todas las bibliotecas y las fuentes misc; de Homebrew
solo salen Qt 5 y los datos xkb (`xkeyboard-config`). `./check-deps.sh` compara esas dos con el lock y avisa
(`DIFIERE`/`FALTA`, salida 1); ejecutarlo antes de construir una version que se vaya a distribuir.
Para actualizar una dependencia: bajar el tarball nuevo, verificar sha256, subirlo al espejo (en
`<nombre>/<version>/<nombre>-<version>-src.<ext>`) y cambiar la fila en `qvd-macos-deps` y aqui.

## Dependencias de compilacion (Homebrew; no se enlazan ni van en la app)

cmake meson ninja pkgconf autoconf automake libtool gettext (msgfmt) xorgproto xtrans util-macros xcb-proto font-util
bdftopcf mkfontscale libffi (solo para compilar glib) y las cabeceras de libxt/libsm/libice (configure de libXmu).
Van en la app desde Homebrew: `qt@5` y los datos de `xkeyboard-config`. Las formulas de bibliotecas X, pulseaudio,
glib, etc. ya no hacen falta para construir.
