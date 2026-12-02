[[_TOC_]]

# qvd-client-qt

Qt version of the QVD client

## Other documentation

* [USBIP-QVD-Flow.md](doc/USBIP-QVD-Flow.md). This is basically how the perl client used to work and works as reference for the QT one
* [Help](doc/help.md). Please invoke `QVD_Client --help`
* [Release Strategy](doc/RELEASE_STRATEGY.md)
* [Changelog](CHANGELOG.md)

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

