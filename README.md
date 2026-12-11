English · [Español](README.es.md)

[[_TOC_]]

# qvd-client-qt

Qt version of the QVD client

## Other documentation

* [USBIP-QVD-Flow.md](doc/USBIP-QVD-Flow.md). This is basically how the perl client used to work and works as reference for the QT one
* [Help](doc/qvd_client_help.md). Please invoke `QVD_Client --help`
* [Release Strategy](doc/RELEASE_STRATEGY.md)
* [Changelog](CHANGELOG.md)

## Installing the Linux packages

Packages are published with each release for Ubuntu 22.04, 24.04 and 26.04
(amd64) and Rocky Linux 9 and 10 (x86_64). They are not signed yet.

Ubuntu: the client needs `libqvdclient`, published next to it. Install both
files in one command so that apt resolves everything else from the Ubuntu
repositories:

```
sudo apt install ./libqvdclient_5.2.1_ubuntu24.04_amd64.deb ./qvd-client-qt_5.2.1_ubuntu24.04_amd64.deb ./qvd-pulseaudio_12.1-1+noble1_amd64.deb
```

Rocky Linux: the Qt 5 libraries (Qt5Charts on Rocky 9, all of Qt 5 on Rocky 10)
and `nxproxy` are not in the base repositories; they come from EPEL and CRB.
On a clean installation:

```
sudo dnf install epel-release
sudo dnf config-manager --set-enabled crb
sudo dnf install ./qvd-client-qt-5.2.1.el9.x86_64.rpm ./qvd-pulseaudio-12.1-10.el9.x86_64.rpm ./qvd-pulseaudio-libs-12.1-10.el9.x86_64.rpm
```

Audio: compressed audio (`--audio --audio-compression`) and the microphone need
the QVD build of PulseAudio (`qvd-pulseaudio`, installed in `/usr/lib/qvd`),
published next to the client for each distribution (`jammy1`, `noble1` and
`resolute1` for Ubuntu 22.04, 24.04 and 26.04; `el9` and `el10` for Rocky).
The distribution PulseAudio has no Opus support, so without `qvd-pulseaudio`
the session works but the sound does not reach the client. The client packages
list it as a recommended package (`Recommends`), which is only installed
automatically when it is in a repository; with the files downloaded from the
release, pass it on the same command line as above. On Rocky 10 the
distribution has PipeWire (`pipewire-pulseaudio`) and no PulseAudio: the client
still uses `qvd-pulseaudio` for its own audio instance.

## Compilation

### Dependencies (Debian/Ubuntu)

```
sudo apt-get install -y build-essential cmake qtbase5-dev qtbase5-dev-tools \
  qttools5-dev qttools5-dev-tools libqt5charts5-dev libqt5svg5-dev \
  libxt-dev libxkbfile-dev libx11-dev imagemagick
```

`libxt-dev` and `libxkbfile-dev` are needed by `helpers/keyboarddetector.cpp`
(`X11/Intrinsic.h` and `X11/extensions/XKBrules.h`), `libqt5charts5-dev` and
`libqt5svg5-dev` by the GUI, and `imagemagick` (`convert`) to generate the
app icons at build time. These are already declared in
`packaging/files/deb/debian/control` for the official `.deb` package, but
weren't documented here for a manual build.

The project also builds with Qt6 (`find_package(QT NAMES Qt6 Qt5 ...)`); the
CMake files use `Qt${QT_VERSION_MAJOR}::...` throughout so either toolchain
works, whichever `qtbase-dev`/`qtbase5-dev` you have installed.

### Build

```
cd qtclient
mkdir -p build
cd build
cmake ..
cmake --build .
./gui/QVD_Client
```

## Debugging

```
cd qtclient
mkdir -p debug
cd debug
cmake -DCMAKE_BUILD_TYPE=Debug ..
cmake --build .
./gui/QVD_Client
```

## Test Guide

There is an initial test guide in [qvd_client_test_guide.md](doc/qvd_client_test_guide.md)

## Visual Studio Code settings

### Extensions

Install the extensions:
- C/C++ Extension Pack
- CMake tools
- CodeLLDB

### launch.json

Add the following in .vscode/launch.json, you can use the shortcute (F5)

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

Add the following in .vscode/tasks.json (you can use the shourtcut Ctrl-Shift-B)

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

### Formatting

In Settings->

```
"editor.wordWrap": "wordWrapColumn",
"editor.wordWrapColumn": 120,
"C_Cpp.formatting": "{ BasedOnStyle: Google, IndentWidth: 4, ColumnLimit: 0}"
```

