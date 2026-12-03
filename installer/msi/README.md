# MSI del servicio privilegiado QvdUsbHelper (#119)

VALIDADO de punta a punta en la VM de compilación Windows 10 el 26-ago-2026 (compilar → instalar →
verificar → desinstalar → reinstalar). Ver sección "Validación real (VM de compilación,
26-ago-2026)" más abajo para comandos y salidas exactas. No confundir con el
instalador normal (`installer/build.ps1` + QtIFW), que sigue siendo el camino
para instalar la propia app `QVD_Client.exe`.

## Alcance de este MSI

Instala **solo** la pieza que no tiene ninguna alternativa sin privilegios de
administrador: el servicio Windows `QvdUsbHelper` (`LocalSystem`) que evita el
prompt de UAC en cada bind/unbind de USBIP (ver `installscript.qs`,
`setupUsbHelperService()`, y el hallazgo de negocio "el prompt UAC no es
aceptable en banca/telco" que motivó ese servicio).

Deliberadamente **fuera de alcance** en esta primera pasada (documentado, no
implementado):

- **Runtime VC++ Redistributable** (2010/2019): se podría añadir como paquete
  encadenado en un WiX Bundle (Burn) apuntando a los `.exe` oficiales de
  Microsoft, sin reimplementar su lógica de detección — WiX Burn ya sabe
  hacer eso de forma nativa (`<ExePackage>` con `DetectCondition`).
- **usbipd-win**: mismo patrón, encadenar su propio `.msi` oficial como
  `<MsiPackage>` en el Bundle en vez de reimplementar `installMSI()`.

Es decir: el `.wxs` de este directorio es el *paquete MSI* de la pieza
crítica; el despliegue real por GPO/SCCM/Intune probablemente querrá
envolver este MSI + el de usbipd-win + el redist en un **Bundle** (`.exe`
de Burn) que instale los tres en orden. Ese Bundle no está hecho todavía
— es el siguiente paso obvio una vez validado este MSI suelto.

## Por qué WiX y no QtIFW

QtIFW (usado por `installer/build.ps1` para `QVD_Client.exe`) no tiene
salida nativa a `.msi` — ver el informe de viabilidad
(informe interno de viabilidad del MSI por usuario).
WiX Toolset sí, y es el estándar de facto para MSIs hechos a mano.

## Contenido

- `QvdUsbHelper.wxs` — fuente WiX v4/v5. Instala `qvdusbhelper.exe` en
  `Program Files\QVDProject\QVD Client Helper`, registra el servicio y crea
  el grupo local `QvdUsbUsers` (mismo patrón que `setupUsbHelperService()`
  en `installscript.qs`, para no divergir del comportamiento ya validado).
- `make-msi.ps1` — compila el `.wxs` a `.msi` con `wix build` (WiX v4/v5,
  instalable con `dotnet tool install --global wix`). Toma la ruta al
  `qvdusbhelper.exe` ya compilado como parámetro.

## Validación real (VM de compilación, 26-ago-2026)

Checkout limpio de esta rama en `C:\src\qvd-client-qt-119` (VM
de compilación Windows 10).

**1. WiX Toolset y extensión.** WiX 5.0.2 ya estaba instalado en
`C:\dotnet\tools\wix.exe` (`5.0.2+aa65968c`). La extensión de utilidades NO
estaba y hubo que fijar versión explícita porque `wix extension add
WixToolset.Util.wixext` sin versión resuelve 7.0.0 (incompatible con WiX 5):

```
& C:\dotnet\tools\wix.exe extension add WixToolset.Util.wixext/5.0.2
```
→ `wix extension list` confirma `WixToolset.Util.wixext 5.0.2`.

**2. Compilación de `qvdusbhelper.exe`.** No existe flag `ENABLE_USBIP`: el
target `qvdusbhelper` se añade incondicionalmente para `WIN32` en
`qtclient/CMakeLists.txt`. Se configuró con MSVC 2019 BuildTools + Ninja +
Qt 5.15.2 (mismo patrón que `installer/build.ps1`), con un matiz: el
Windows SDK 10.0.19041.0 de esta VM no está registrado, así que
`vcvarsall.bat x64` no añadía `rc.exe`/`kernel32.lib` al PATH/LIB — hubo que
añadir manualmente `Windows Kits\10\bin\...\x64`, `Lib\...\um\x64` y
`Lib\...\ucrt\x64`. Con eso:

```
cmake C:\src\qvd-client-qt-119\qtclient -G Ninja      # en C:\build\qvd-119
cmake --build . --target qvdusbhelper
```
→ `[2/2] Linking CXX executable qvdusbhelper.exe`, binario de 328192 bytes en
`C:\build\qvd-119\qvdusbhelper.exe`.

**3. Generación del MSI.**
```
.\make-msi.ps1 -QvdUsbHelperExePath C:\build\qvd-119\qvdusbhelper.exe -Version 5.1.0
```
→ `MSI generado: C:\src\qvd-client-qt-119\installer\msi\QvdUsbHelper-5.1.0.msi`.

**4. Instalación en limpio** (VM sin el servicio previamente registrado):
```
msiexec /i QvdUsbHelper-5.1.0.msi /quiet /l*v C:\install119.log
```
Confirmado con comandos reales tras la instalación:
- `Get-Service QvdUsbHelper` → `Running`.
- `Get-CimInstance Win32_Service -Filter "Name='QvdUsbHelper'"` →
  `StartMode=Auto`, `PathName="C:\Program Files\QVDProject\QVD Client
  Helper\qvdusbhelper.exe"` (Program Files de 64 bits, confirma
  `ProgramFiles64Folder`).
- `Get-LocalGroup QvdUsbUsers` → existe.
- `Get-LocalGroupMember QvdUsbUsers` → `NT AUTHORITY\Usuarios autentificados` (S-1-5-11).
- `Test-Path \\.\pipe\QvdUsbHelper` → `True`.

**5. Desinstalación limpia, por ProductCode (no por ruta al .msi)**, tal
como ya documentaba `make-msi.ps1`:
```
$code = (Get-Package -Name "QVD USB Helper").FastPackageReference   # {1A92E86A-6322-4703-B902-1055A0673E22}
msiexec /x $code /quiet /l*v C:\uninstall119.log
```
El log confirma `Product: QVD USB Helper -- Removal completed
successfully.` Verificado tras la desinstalación:
- `Get-Service QvdUsbHelper` → no existe.
- `Get-LocalGroup QvdUsbUsers` → no existe.
- `Test-Path \\.\pipe\QvdUsbHelper` → `False`.
- `Test-Path "C:\Program Files\QVDProject\QVD Client Helper"` → `False`.

**6. Reinstalación final.** Se volvió a instalar el mismo MSI para dejar la
VM de compilación en el estado "normal" de referencia (necesario además para la
validación de #120/MR !80, que asume el helper ya desplegado). Estado final
confirmado: servicio `Running`, grupo presente, pipe responde (`Test-Path
\\.\pipe\QvdUsbHelper` → `True`).

Con esto, #119 queda validado de punta a punta con evidencia real: compila,
instala en limpio, el servicio/grupo/pipe quedan como se espera, desinstala
limpio por ProductCode, y vuelve a instalar sin problemas.

## Pendiente

1. Despliegue real vía GPO Software Installation en un lab de dominio — no
   se ha probado, sigue siendo el siguiente paso obvio ahora que el MSI
   suelto está validado.
2. El Bundle (Burn) que encadene este MSI + usbipd-win + el redist VC++
   sigue sin implementarse (ver sección "Alcance de este MSI" arriba).
