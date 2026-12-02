# Validación real de #120 (instalación per-user sin admin) — VM 502, 26-ago-2026

Rama `120-peruser-install` (MR !80). Segunda sesión de validación, tras un
hallazgo real en la sesión anterior: aunque `needsPrivilegedSetup()` detectaba
correctamente que los prerrequisitos (VC++ redist x2, `usbipd`,
`QvdUsbHelper`) ya estaban presentes y el script saltaba
`installer.gainAdminRights()`, el asistente QtIFW seguía mostrando por
defecto `C:/Program Files/QVDProject/QVD_Client` como carpeta de instalación
— y esa ruta exige UAC en Windows sin importar la lógica del script. El
objetivo original de #120 ("sin admin cuando el helper ya está") **no se
cumplía**, pese a que `elevatedInstall` era `false`.

## Causa raíz real (confirmada por código Y en vivo, no solo por inspección)

`config.xml.in` declara:

```xml
<TargetDir>@ApplicationsDirUser@\QVDProject\QVD_Client</TargetDir>
<AdminTargetDir>@ApplicationsDir@\QVDProject\QVD_Client</AdminTargetDir>
```

La expectativa (y la de QtIFW documentada) es que `TargetDir` resuelva a la
variante per-user cuando el instalador NO corre elevado. Dos problemas reales
encontrados al bajar al código fuente de QtIFW 4.6.1 (mismo build que el
instalado en la VM 502, `C:\Qt\QtIFW-4.6.1`) y confirmarlos en vivo:

1. **El switch automático `TargetDir`↔`AdminTargetDir` de QtIFW es
   Linux-only.** En `packagemanagercore_p.cpp::initialize()`:
   ```cpp
   #ifdef Q_OS_LINUX
       if (m_launchedAsRoot && isInstaller())
           m_data.setValue(scTargetDir, replaceVariables(m_data.settings().adminTargetDir()));
   #endif
   ```
   En Windows este bloque no existe: declarar `<AdminTargetDir>` en
   `config.xml` no tiene ningún efecto automático ahí, elevado o no.

2. **`@ApplicationsDirUser@` es un alias muerto de `@ApplicationsDir@` en
   Windows** (el bug real). En
   `packagemanagercoredata.cpp::addDynamicPredefinedVariables()`:
   ```cpp
   QString dirUser = dir;   // dir = CSIDL_PROGRAM_FILES en Windows
   #ifdef Q_OS_MACOS
       dirUser = QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation).value(0);
   #endif
   addNewVariable(QLatin1String("ApplicationsDirUser"), dirUser);
   ```
   Solo macOS tiene una rama que diferencia `ApplicationsDirUser` de
   `ApplicationsDir`. En Windows (y Linux) **ambas variables valen
   literalmente lo mismo** (`C:/Program Files`). Confirmado en vivo con una
   build de diagnóstico que forzaba `TargetDir` a
   `"[[" + installer.value("ApplicationsDirUser") + "]]\\QVD_Client"`: el
   asistente mostró `[[C:/Program Files]]/QVD_Client` — es decir,
   `ApplicationsDirUser` valía `C:/Program Files`, nunca una ruta de usuario.

   Esto significa que la premisa completa de `config.xml.in` desde el día 1
   (usar `@ApplicationsDirUser@` para la instalación per-user en Windows)
   nunca funcionó como se pensaba — independientemente de #120.

## Fix aplicado

En `installscript.qs`, dentro de `Component()`, tras decidir
`component.elevatedInstall`, el script ahora fija `TargetDir` explícitamente
él mismo en vez de confiar en la resolución de QtIFW:

- **Elevado** (helper ausente, instalación fresca): `TargetDir` =
  `installer.value("ApplicationsDir") + "\QVDProject\QVD_Client"` (equivalente
  al comportamiento pre-#120, ruta de máquina).
- **No elevado** (helper presente, instalación fresca): `TargetDir` =
  `installer.environmentVariable("LOCALAPPDATA") + "\Programs\QVDProject\QVD_Client"`
  — mismo convenio que ya usa el MSI per-user de #131/!82
  (`%LocalAppData%\Programs\QVDProject\QVD Client`).
- **Herramienta de mantenimiento** (desinstalar/actualizar,
  `!installer.isInstaller()`): NO se toca `TargetDir` — se deja el valor que
  la propia maintenancetool ya trae de su configuración local
  (`readMaintenanceConfigFiles()`), sea per-user o de máquina. Sobrescribirlo
  aquí habría roto la desinstalación de una instalación per-user apuntándola
  a Program Files.

## Validación en vivo — CONFIRMADA con evidencia real (RDP + capturas)

Sesión con acceso RDP real esta vez (puerto 3389 alcanzable desde el LXC
Linux vía `xfreerdp3` + `Xvfb` + `xdotool`/`import` para capturas), como
`qvdmsitest` (usuario local sin privilegios, confirmado no-admin,
contraseña reseteada esta sesión ya que no había quedado documentada).

Con los cuatro prerrequisitos presentes (`QvdUsbHelper` y `usbipd` en
`Running`, confirmado con `Get-Service` antes de empezar):

1. **Sin prompt de UAC en ningún punto del asistente** — confirmado con
   capturas de pantalla reales en cada página del wizard (Bienvenido →
   Carpeta de instalación → instalando → terminado).
2. **Carpeta de instalación por defecto** =
   `C:/Users/<usuario>/AppData/Local/Programs/QVDProject/QVD_Client`
   (per-user real, NO Program Files).
3. **Instalación completada** ("Instalación completada. Todos los
   componentes fueron instalados.") sin ninguna interacción de elevación.
4. **`QVD_Client.exe` arranca y funciona** para `qvdmsitest`: se lanzó tras
   la instalación y mostró la pantalla de login normal (usuario/contraseña,
   logo QVD).

Caso admin (helper ausente) **no se volvió a ejercitar en vivo** esta sesión
— `isServiceInstalled()` solo comprueba que el servicio esté *registrado*
(`sc query` código 0), no que esté *Running*, así que `Stop-Service` no basta
para simular el caso "ausente"; habría que `sc delete QvdUsbHelper` de verdad,
lo cual es disruptivo de reinstalar correctamente para otras pruebas en esta
VM compartida. Se decidió NO hacerlo (criterio explícito del encargo: no
dejar la VM en peor estado). En su lugar, se verificó por código +
comprobación en vivo de la variable usada
(`installer.value("ApplicationsDir")` confirmado como `C:/Program Files` en
esta misma sesión) que la rama elevada usa exactamente el mismo valor
resultante que el código pre-#120, y que `installer.gainAdminRights()` (única
llamada que dispara el UAC) no cambió de comportamiento — solo cambió CÓMO se
calcula el `TargetDir` para el caso elevado, no si se eleva o no.

## Build usado

Build de prueba funcional (sin firma, sin assets completos de despliegue —
igual que la sesión anterior), esta vez desde un checkout aislado
`C:\src\qvd-client-qt-120b` / `C:\build\qvd-120b` (copia de
`C:\src\qvd-client-qt-120`, mismo binario base) para no interferir con otro
agente trabajando en paralelo en la VM sobre #125 (nxproxy). Recompilado 5
veces en esta sesión mientras se acotaba la causa raíz (cada iteración
verificada en vivo por RDP, no solo por inspección de código).

## Estado final dejado en la VM 502

- `QvdUsbHelper` y `usbipd`: `Running` (sin cambios netos — se detuvo
  `QvdUsbHelper` brevemente para un intento de prueba del caso admin y se
  volvió a arrancar de inmediato al comprobar que no servía para el test).
- Contraseña de `qvdmsitest` reseteada a un valor nuevo (no estaba
  documentada de la sesión anterior); usuario sigue sin privilegios de
  administrador.
- QVD Client quedó instalado per-user en el perfil de `qvdmsitest`
  (evidencia de la validación, se puede dejar o limpiar).
- Checkout adicional `C:\src\qvd-client-qt-120b` y build
  `C:\build\qvd-120b` quedan en la VM (mismo patrón que `-120`/`-119`, no se
  limpiaron, siguiendo la convención ya establecida en la VM de esta
  iniciativa).
