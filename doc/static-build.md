# Static build of libqvdclient / QVD_Client (issue #46, point 2)

## What `BUILD_STATIC_QVDCLIENT` does today

```sh
cmake -S qtclient -B build -DBUILD_STATIC_QVDCLIENT=ON
cmake --build build
```

With the option **ON** (default **OFF**, normal builds are unaffected):

* `libqvdclient.a` is built **in addition to** `libqvdclient.so` (both are
  installed to `${CMAKE_INSTALL_LIBDIR}`). The `.a` is the artifact needed for
  a future iOS port, where Qt kits are static-only.
* `QVD_Client` links against `libqvdclient.a` instead of the `.so`, so the
  binary no longer needs `libqvdclient.so` at runtime.
* `QVD_Client` is linked with `-static-libgcc -static-libstdc++`, removing
  `libstdc++.so.6` / `libgcc_s.so.1` from the binary's own `NEEDED` list.

Verified on Ubuntu 24.04 (Qt 5.15.13):

```
$ readelf -d QVD_Client | grep NEEDED     # BUILD_STATIC_QVDCLIENT=ON
 libQt5Network.so.5  libQt5Charts.so.5  libQt5Widgets.so.5  libQt5Gui.so.5
 libQt5Core.so.5  libX11.so.6  libm.so.6  libc.so.6  ld-linux-x86-64.so.2
```

Compared with the default build, `libqvdclient.so`, `libstdc++.so.6` and
`libgcc_s.so.1` are gone from the direct dependencies. What remains dynamic is
Qt itself, X11 and glibc.

## OpenSSL: where the dependency actually is

`ldd QVD_Client` does **not** show `libssl`/`libcrypto` — not because the
dependency is gone, but because it is hidden inside Qt: the client only uses
OpenSSL through `QSslSocket` (Qt5Network), and distro builds of Qt load
OpenSSL with `dlopen()` at runtime. Verified at runtime on Ubuntu 24.04:

```
QSslSocket::sslLibraryVersionString() -> "OpenSSL 3.0.13 30 Jan 2024"
/proc/self/maps                       -> /usr/lib/x86_64-linux-gnu/libcrypto.so.3
```

Consequence: linking `libssl.a`/`libcrypto.a` into `QVD_Client` would **not**
remove the runtime OpenSSL dependency — Qt5Network would still `dlopen`
`libssl.so.3` from the system. The OpenSSL dependency can only be removed by
rebuilding **Qt itself** statically with `-openssl-linked` against static
OpenSSL.

The static OpenSSL libraries themselves are readily available: on
Debian/Ubuntu, `libssl-dev` ships `libssl.a` (1.2 MB) and `libcrypto.a`
(10 MB). They are only useful together with a static Qt (below).

## What is missing for a fully static binary: a static Qt

Neither the distro packages nor the official Qt online installer /
`aqtinstall` provide a **static** Qt for desktop Linux — official desktop
binaries are dynamic only (iOS kits are the exception: always static).
A static Qt must be built from source, once, e.g.:

```sh
# prerequisites: libssl-dev (provides libssl.a/libcrypto.a), X11/xcb dev packages
./configure -static -release -opensource -confirm-license \
            -openssl-linked OPENSSL_LIBS="-lssl -lcrypto" \
            -qt-zlib -qt-libpng -qt-freetype -qt-pcre -qt-harfbuzz \
            -nomake examples -nomake tests \
            -prefix /opt/qt-5.15-static
make -j$(nproc) && make install
```

Ballpark on lab hardware (4 cores): 1–3 h build time, ~10–15 GB of disk for
source + build tree, ~1 GB installed. Then point this project at it with
`-DCMAKE_PREFIX_PATH=/opt/qt-5.15-static`.

Two extra caveats when that step is taken:

* **Static Qt5 plugins are not linked automatically** by CMake (Qt6 fixed
  this). The application must import the platform plugin explicitly
  (`Q_IMPORT_PLUGIN(QXcbIntegrationPlugin)` + linking the plugin libs), or it
  will abort at startup with "could not find or load the Qt platform plugin".
* **Licensing**: Qt under LGPLv3 requires that users can relink against a
  modified Qt (providing object files satisfies this). The QVD client is
  GPL-3.0, which is compatible, but packaging should keep this in mind.

## Out of scope by design

* `nxproxy` and `xfreerdp` are separate helper **processes** launched by the
  backends (`QVDNXBackend` / `XFreeRDPBackend`), not linked libraries. Static
  linking does not apply; for a self-contained bundle they must be shipped
  alongside the binary.
* On **Android**, self-containment is achieved by packaging (all `.so` files,
  including Qt and OpenSSL, travel inside the APK — see the commented
  `ANDROID_EXTRA_LIBS` block in `gui/CMakeLists.txt`), not by static linking.
  The `libqvdclient.a` target is primarily for **iOS**.

## Status summary

| Dependency                    | Static today | Notes                                        |
|-------------------------------|--------------|----------------------------------------------|
| libqvdclient                  | yes          | `libqvdclient.a`, embedded in `QVD_Client`   |
| libstdc++ / libgcc            | yes          | `-static-libstdc++ -static-libgcc`           |
| Qt5 (Core/Network/Widgets/…)  | no           | needs one-off static Qt build (see above)    |
| OpenSSL                       | no           | dlopen'd by Qt; falls out of the static Qt step |
| X11 / glibc                   | no           | standard practice is to keep these dynamic   |
