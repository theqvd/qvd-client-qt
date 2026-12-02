# MSI de la app completa "sin USBIP", instalación per-user (#131)

Empaqueta `QVD_Client.exe` + todas sus dependencias (windeployqt,
pulseaudio, vcxsrv, nx, traducciones) en un `.msi` instalable **sin
privilegios de administrador**, para la variante `ENABLE_USBIP=OFF` (#122).

No confundir con `installer/msi/QvdUsbHelper.wxs` (#119), que empaqueta
*solo* el servicio privilegiado `QvdUsbHelper` y necesariamente requiere
UAC (`LocalSystem`) — ese es el MSI "con USBIP".

## Por qué per-user sin problema aquí

La variante `ENABLE_USBIP=OFF` no compila ni empaqueta ningún componente
que necesite privilegios de sistema (nada de `qvdusbhelper.exe`, nada de
`usbipd-win`, nada de registro de servicio). Sin ningún componente
privilegiado no hay ninguna razón técnica para pedir elevación, así que
`App.wxs` usa `Package Scope="perUser"` (WiX v4/v5), que instala en
`%LocalAppData%\Programs\QVDProject\QVD Client` sin tocar `Program Files`
ni el registro de máquina.

## Contenido

- `stage-nousbip.ps1` — compila `qtclient` con `-DENABLE_USBIP=OFF` y arma
  un directorio de staging igual al que produce la fase "Copying data" de
  `installer/build.ps1`, pero sin `qvdusbhelper.exe`, sin firmar y sin
  invocar QtIFW (ese staging alimenta este MSI, no el instalador `.exe`
  tradicional). Verifica activamente que `qvdusbhelper.exe` **no** aparezca
  en el árbol de build antes de continuar — si apareciera, aborta.
- `GenerateFiles.ps1` — harvesta el staging a un fragmento WiX
  (`Files.generated.wxs`, no versionado) con un `Component`/`File` por
  fichero real y GUIDs deterministas (hash de la ruta relativa), para no
  mantener la lista a mano cada vez que `windeployqt` cambie sus
  dependencias.
- `App.wxs` — paquete principal: directorio per-user, acceso directo en el
  menú Inicio, feature único con el grupo de componentes harvestados.
- `make-msi.ps1` — orquesta harvest + `wix build`.

## Uso

```powershell
.\stage-nousbip.ps1 -StageDir C:\stage\qvd-client-nousbip
.\make-msi.ps1 -StageDir C:\stage\qvd-client-nousbip -Version 4.4.0
```

Requiere WiX Toolset v5 (`dotnet tool install --tool-path <dir> wix
--version 5.0.2` + `wix extension add WixToolset.Util.wixext/5.0.2` — la
versión de la extensión debe coincidir con la del `wix` CLI, si no falla
con `WIX6101`). WiX v7 (la que instala `dotnet tool install ... wix` sin
fijar versión) exige aceptar la OSMF EULA (`WIX7015`); se evitó fijando
v5.0.2 en línea con el prototipo de #119.

## Sin firmar

El `.msi` generado **no está firmado** — el certificado de firma de código
EV (SSL.com) requiere un YubiKey físico que no está disponible en esta
sesión (ver `installer/build.ps1`, thumbprint
`77084494d76d635a8700a6405a9adb8781604522`, y #130). Firmar el `.msi`
final es un paso manual pendiente, igual que para el prototipo de #119.

## Validación

Ver el comentario de validación en el MR asociado a #131 para el registro
real de comandos ejecutados en la VM de compilación Windows 10.

## Build de release sin USB (portable + MSI) con versión explícita

Desde un checkout git limpio de la rama a publicar, en la máquina de build
(VS2019, Qt 5.15.2 msvc2019_64, CMake, Ninja, WiX 5.0.2 +
WixToolset.Util.wixext, OpenSSL 1.1.1w en `C:\openssl-1.1.1w`,
`C:\Program Files (x86)\QVD Client` con `pulseaudio`, `vcxsrv` y
`win-sftp-server.exe`, y el bundle de nxproxy en `external\nx`):

    .\installer\msi-app\release-nousbip.ps1 -Version 5.1.3 -OutDir C:\out\5.1.3

Genera en `-OutDir`: `stage\` (lo que se firma), 
`qvd-client-portable-nousbip-<Version>.zip`,
`qvd-client-nousbip-<Version>.msi`, `SHA256SUMS` y `BUILDINFO.txt`
(versión, commit, FileVersion). Falla si el checkout tiene cambios sin
commit o si `QVD_Client.exe` no lleva la versión pedida. No firma: los
binarios firmados se reinyectan después en `stage\` y se vuelve a generar
el portable y el MSI (`make-msi.ps1 -StageDir ... -Version ...`).

El staging quita las DLL del bundle de nx que nadie importa ni carga
(`libeay32`, `ssleay32`, `libssh`, `msvcr120`, `zlib1`, MinGW,
`cygcrypto-1.0.0`, `cygedit-0`, `cygncursesw-10`, `cygssp-0`); `check-deps`
verifica que no falta ninguna.

El MSI crea dos reglas del Firewall de Windows («QVD Client (bloqueo
entrante)», entrada bloqueada para `vcxsrv.exe` y `nxproxy.exe`) solo si se
instala con privilegios (`Privileged`); sin privilegios se instala igual,
sin reglas. Se borran al desinstalar.

## Build de release con USB (portable + MSI de la app + MSI del servicio)

    .\installer\msi-app\release-usbip.ps1 -Version 5.1.3 -OutDir C:\out\5.1.3-usbip

Mismos requisitos que la variante sin USB. Genera `stage\` (app),
`helper\qvdusbhelper.exe`, `qvd-client-portable-<Version>.zip` (con
`qvdusbhelper.exe` en la raíz), `qvd-client-usbip-<Version>.msi` (per-user,
reglas de Firewall si se instala con privilegios) y
`qvd-usbhelper-<Version>.msi` (servicio QvdUsbHelper, per-machine). La
redirección USB necesita además usbipd-win en el equipo, que no va en ningún
paquete.

En las dos variantes, `installer\strip-nx.ps1` quita `bin\VERSION` y los
símbolos de depuración de `nxproxy.exe`/`cygXcomp-3.dll` (con eso
`nxproxy.exe` pierde su firma y va en el lote a firmar).
