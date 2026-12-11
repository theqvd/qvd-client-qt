[English](README.md) · Español

# qvd-client-qt

Versión en Qt del cliente de QVD

## Otra documentación

* [USBIP-QVD-Flow.md](doc/USBIP-QVD-Flow.md). Describe cómo funcionaba el cliente Perl y sirve de referencia para el cliente Qt (en inglés)
* [Ayuda](doc/qvd_client_help.md). Ejecuta `QVD_Client --help`
* [Estrategia de versiones](doc/RELEASE_STRATEGY.md)
* [Registro de cambios](CHANGELOG.md)

## Instalación de los paquetes para Linux

Con cada versión se publican paquetes para Ubuntu 22.04, 24.04 y 26.04
(amd64) y para Rocky Linux 9 y 10 (x86_64). Todavía no están firmados.

Ubuntu: el cliente necesita `libqvdclient`, que se publica junto a él. Instala
ambos ficheros con un solo comando para que apt resuelva el resto de
dependencias desde los repositorios de Ubuntu:

```
sudo apt install ./libqvdclient_5.2.1_ubuntu24.04_amd64.deb ./qvd-client-qt_5.2.1_ubuntu24.04_amd64.deb ./qvd-pulseaudio_12.1-1+noble1_amd64.deb
```

Rocky Linux: las bibliotecas de Qt 5 (Qt5Charts en Rocky 9, todo Qt 5 en Rocky 10)
y `nxproxy` no están en los repositorios base; vienen de EPEL y CRB.
En una instalación limpia:

```
sudo dnf install epel-release
sudo dnf config-manager --set-enabled crb
sudo dnf install ./qvd-client-qt-5.2.1.el9.x86_64.rpm ./qvd-pulseaudio-12.1-10.el9.x86_64.rpm ./qvd-pulseaudio-libs-12.1-10.el9.x86_64.rpm
```

Audio: el audio comprimido (`--audio --audio-compression`) y el micrófono
necesitan la compilación de PulseAudio de QVD (`qvd-pulseaudio`, instalada en
`/usr/lib/qvd`), que se publica junto al cliente para cada distribución
(`jammy1`, `noble1` y `resolute1` para Ubuntu 22.04, 24.04 y 26.04; `el9` y
`el10` para Rocky). El PulseAudio de la distribución no admite Opus, de modo
que sin `qvd-pulseaudio` la sesión funciona, pero el sonido no llega al
cliente. Los paquetes del cliente lo declaran como paquete recomendado
(`Recommends`), que solo se instala automáticamente cuando está en un
repositorio; con los ficheros descargados de la release, indícalo en la misma
línea de comandos que arriba. En Rocky 10 la distribución incluye PipeWire
(`pipewire-pulseaudio`) y no PulseAudio: el cliente sigue usando
`qvd-pulseaudio` para su propia instancia de audio.

## Compilación

### Dependencias (Debian/Ubuntu)

```
sudo apt-get install -y build-essential cmake qtbase5-dev qtbase5-dev-tools \
  qttools5-dev qttools5-dev-tools libqt5charts5-dev libqt5svg5-dev \
  libxt-dev libxkbfile-dev libx11-dev imagemagick
```

`libxt-dev` y `libxkbfile-dev` los necesita `helpers/keyboarddetector.cpp`
(`X11/Intrinsic.h` y `X11/extensions/XKBrules.h`), `libqt5charts5-dev` y
`libqt5svg5-dev` la interfaz gráfica, e `imagemagick` (`convert`) para generar
los iconos de la aplicación durante la compilación. Ya están declaradas en
`packaging/files/deb/debian/control` para el paquete `.deb` oficial, pero no
estaban documentadas aquí para una compilación manual.

El proyecto también se compila con Qt6 (`find_package(QT NAMES Qt6 Qt5 ...)`);
los ficheros de CMake usan `Qt${QT_VERSION_MAJOR}::...` en todo el proyecto, así
que sirve cualquiera de las dos versiones, la que tengas instalada
(`qtbase-dev` o `qtbase5-dev`).

### Compilar

```
cd qtclient
mkdir -p build
cd build
cmake ..
cmake --build .
./gui/QVD_Client
```

## Depuración

```
cd qtclient
mkdir -p debug
cd debug
cmake -DCMAKE_BUILD_TYPE=Debug ..
cmake --build .
./gui/QVD_Client
```

## Guía de pruebas

Hay una guía de pruebas inicial en [qvd_client_test_guide.md](doc/qvd_client_test_guide.md) (en inglés)

## Configuración de Visual Studio Code

### Extensiones

Instala las extensiones:
- C/C++ Extension Pack
- CMake tools
- CodeLLDB

### launch.json

Añade lo siguiente en .vscode/launch.json; podrás usar el atajo (F5)

```
{
    "version": "0.2.0",
    "configurations": [
        {
            "name": "Debug QVD_Client (CodeLLDB)",
            "type": "lldb",
            "request": "launch",
            "program": "${workspaceFolder}/qtclient/debug/gui/QVD_Client",
            "args": [],
            "cwd": "${workspaceFolder}/qtclient/debug/gui",
            "stopOnEntry": false,
            "env": {},
            "externalConsole": false        }
    ]
}
```

### task.json

Añade lo siguiente en .vscode/tasks.json (podrás usar el atajo Ctrl-Shift-B)

```
{
    "version": "2.0.0",
    "tasks": [
        {
            "label": "CMake: build",
            "type": "shell",
            "options": {
                "cwd": "${workspaceFolder}/qtclient/debug"
            },
            "command": "cmake -DCMAKE_BUILD_TYPE=Debug .. && cmake --build ."
        }
    ]
}
```

### Formato

En Settings->

```
"editor.wordWrap": "wordWrapColumn",
"editor.wordWrapColumn": 120,
"C_Cpp.formatting": "{ BasedOnStyle: Google, IndentWidth: 4, ColumnLimit: 0}"
```
