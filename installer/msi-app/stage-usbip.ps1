<#
Compila qvd-client-qt con -DENABLE_USBIP=ON (por defecto en CMakeLists.txt)
y arma un directorio de staging con exactamente lo que necesita la app para
correr con redirección USB (mismo patrón que stage-nousbip.ps1 para #131,
pero variante "con USBIP").

Deliberadamente NO incluye qvdusbhelper.exe en el staging: ese binario es
el servicio privilegiado que ya instala installer/msi/make-msi.ps1 (#119),
per-machine, una sola vez. La app (QVD_Client.exe) solo necesita el flag de
compilación QVD_ENABLE_USBIP para hablar con el servicio ya instalado vía
named pipe - no necesita su propia copia del binario del servicio.

Para que la redirección USB funcione en la máquina de destino hacen falta
AMBOS MSI instalados: installer/msi/qvd-usbhelper-<ver>.msi (#119, una vez,
per-machine, requiere elevación) + el que genera este script (per-user, sin
elevación).

Uso:
    .\stage-usbip.ps1 -StageDir C:\stage\qvd-client-usbip
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$StageDir,

	[string]$BuildDir = "$env:TEMP\qvd-usbip-build"
)

$ErrorActionPreference = "Stop"

$RepoRoot = Resolve-Path "$PSScriptRoot\..\.."
$QtClientDir = "$RepoRoot\qtclient"
$FilesPath = "C:\Program Files (x86)\QVD Client"
$ExtFiles = "$RepoRoot\external"

$QT_VER = "5.15.2"
$QT_DIR = "C:\Qt"
$QT_COMPILER = "msvc2019_64"
$QT_BIN_PATH = "$QT_DIR\$QT_VER\$QT_COMPILER\bin"
$WINDEPLOYQT = "$QT_BIN_PATH\windeployqt.exe"
# OpenSSL 1.1.1w compilada con VS2019 (installer\openssl\make-openssl.ps1);
# la de Qt\Tools\OpenSSL importa MSVCR100.dll, que un Windows limpio no trae.
$SSL_BIN_PATH = if ($env:QVD_OPENSSL_DIR) { $env:QVD_OPENSSL_DIR } else { "C:\openssl-1.1.1w" }
foreach ($dll in "libssl-1_1-x64.dll","libcrypto-1_1-x64.dll") {
	if (!(Test-Path "$SSL_BIN_PATH\$dll")) { throw "Falta $SSL_BIN_PATH\$dll -- ejecutar installer\openssl\make-openssl.ps1" }
}

$Env:CMAKE_PREFIX_PATH = "$QT_DIR\$QT_VER\$QT_COMPILER\lib\cmake\Qt5"
$env:PATH = "$QT_BIN_PATH;$env:PATH"

$VCVarsAll = "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if (!(Test-Path $VCVarsAll)) {
	$VCVarsAll = "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat"
}

if (! $Env:VCINSTALLDIR) {
	Write-Host "Importando entorno VC++ (vcvarsall x64)..."
	cmd /c "`"$VCVarsAll`" x64 && set" | ForEach-Object {
		if ($_ -match "^(.*?)=(.*)$") { Set-Content "env:\$($matches[1])" $matches[2] }
	}
}

Write-Host "Configurando CMake (ENABLE_USBIP=ON)..."
cmake -S "$QtClientDir" -B "$BuildDir" -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_USBIP=ON
if ($LastExitCode -gt 0) { throw "cmake configure falló con status $LastExitCode" }

Write-Host "Compilando..."
cmake --build "$BuildDir"
if ($LastExitCode -gt 0) { throw "cmake --build falló con status $LastExitCode" }

# Verificación estructural: con ENABLE_USBIP=ON sí debe existir qvdusbhelper.exe
# en el árbol de build (confirma que el flag surtió efecto), pero NO lo copiamos
# al staging de la app - ver nota arriba.
$helperBin = Get-ChildItem -Path $BuildDir -Filter "qvdusbhelper.exe" -Recurse -ErrorAction SilentlyContinue
if (!$helperBin) {
	throw "qvdusbhelper.exe no apareció en el build pese a ENABLE_USBIP=ON - build con USBIP inválido, abortando"
}
Write-Host "qvdusbhelper.exe compilado correctamente en $($helperBin.FullName) (NO se incluye en este staging - lo entrega installer/msi/make-msi.ps1)"

if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
New-Item -Path $StageDir -ItemType Directory | Out-Null
New-Item -Path "$StageDir\translations" -ItemType Directory | Out-Null
New-Item -Path "$StageDir\bin" -ItemType Directory | Out-Null

Write-Host "Copiando ficheros del build..."
Copy-Item -Path "$RepoRoot\LICENSE"                -Destination "$StageDir\LICENSE.txt"
Copy-Item -Path "$BuildDir\gui\*.exe"               -Destination "$StageDir"
Copy-Item -Path "$BuildDir\gui\i18n\*.qm"           -Destination "$StageDir\translations\" -Recurse -ErrorAction SilentlyContinue
Copy-Item -Path "$BuildDir\libqvdclient\*.dll"      -Destination "$StageDir"

Write-Host "Copiando dependencias de runtime..."
Copy-Item -Path "$FilesPath\pulseaudio"             -Destination "$StageDir" -Recurse -ErrorAction SilentlyContinue
Copy-Item -Path "$FilesPath\vcxsrv"                 -Destination "$StageDir" -Recurse -ErrorAction SilentlyContinue
& "$PSScriptRoot\..\add-concrt140.ps1" -Dir "$StageDir"
Copy-Item -Path "$ExtFiles\nx\*"                    -Destination "$StageDir\bin\" -Recurse -ErrorAction SilentlyContinue
# Sin bin\VERSION y sin símbolos de depuración (cygXcomp-3.dll: 14,7 MB -> ~2 MB).
& "$PSScriptRoot\..\strip-nx.ps1" -Dir "$StageDir"
Copy-Item -Path "$FilesPath\win-sftp-server.exe"    -Destination "$StageDir" -ErrorAction SilentlyContinue
Copy-Item -Path "$SSL_BIN_PATH\libcrypto*"          -Destination "$StageDir" -ErrorAction SilentlyContinue
Copy-Item -Path "$SSL_BIN_PATH\libssl*"             -Destination "$StageDir" -ErrorAction SilentlyContinue

Write-Host "Ejecutando windeployqt..."
& $WINDEPLOYQT --verbose=0 "$StageDir"
if ($LastExitCode -gt 0) { throw "windeployqt falló con status $LastExitCode" }

# Doble-check: qvdusbhelper.exe no debe colarse al staging de la app por
# ningún camino (ni Copy-Item ni windeployqt).
if (Test-Path "$StageDir\qvdusbhelper.exe") {
	throw "qvdusbhelper.exe se coló en el staging de la app - debe vivir solo en el MSI de #119, abortando"
}

# windeployqt copia vc_redist.x64.exe "por si acaso", pero un .exe suelto no
# lo ejecuta nadie -- el paquete es Scope="perUser" (sin UAC), así que
# tampoco podríamos correrlo con privilegios aunque quisiéramos. Confirmado
# con una prueba ciega real (VM win11-qvd-client, snapshot 'basecamp' sin
# Visual Studio/redist instalado nunca): QVD_Client.exe crasheaba al lanzar
# con STATUS_DLL_NOT_FOUND (vcruntime140.dll/msvcp140.dll ausentes).
# Fix: despliegue "app-local" de las DLLs reales (Windows las busca primero
# en la carpeta del .exe antes que en System32) -- sin instalador, sin admin.
Remove-Item "$StageDir\vc_redist.x64.exe" -ErrorAction SilentlyContinue
$vcRedistDir = "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Redist\MSVC\14.29.30133\x64\Microsoft.VC142.CRT"
if (!(Test-Path $vcRedistDir)) {
	throw "No se encontró la carpeta de redistribuibles de VC++ en $vcRedistDir -- ajustar la ruta si cambia la versión de VS/toolset"
}
Copy-Item -Path "$vcRedistDir\vcruntime140.dll"   -Destination "$StageDir"
Copy-Item -Path "$vcRedistDir\vcruntime140_1.dll" -Destination "$StageDir"
Copy-Item -Path "$vcRedistDir\msvcp140_1.dll"    -Destination "$StageDir"
Copy-Item -Path "$vcRedistDir\msvcp140.dll"       -Destination "$StageDir"
foreach ($dll in "vcruntime140.dll","vcruntime140_1.dll","msvcp140.dll","msvcp140_1.dll") {
	if (!(Test-Path "$StageDir\$dll")) { throw "$dll no se copió al staging -- app-local runtime incompleto" }
}
Write-Host "Runtime de VC++ desplegado app-local (vcruntime140.dll, vcruntime140_1.dll, msvcp140.dll, msvcp140_1.dll)"

Write-Host "Comprobando dependencias de todo el paquete..."
& "$PSScriptRoot\..\check-deps.ps1" -Dir "$StageDir"
if ($LastExitCode -gt 0) { throw "check-deps: hay DLL importadas que ni van en el paquete ni son de Windows" }

Write-Host -ForegroundColor green "Staging listo en $StageDir"
Get-ChildItem $StageDir -Recurse -File | Measure-Object | ForEach-Object { Write-Host "  $($_.Count) ficheros" }
