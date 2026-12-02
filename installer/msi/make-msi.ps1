<#
PROTOTIPO (#119) -- sin ejecutar aún con éxito (WiX Toolset no estaba
instalado en la VM 502 a la fecha de este prototipo, ver README.md).

Compila QvdUsbHelper.wxs a QvdUsbHelper.msi con WiX Toolset v5
(`dotnet tool install --global wix`, más
`wix extension add WixToolset.Util.wixext` la primera vez, para el
custom action WixQuietExec que usan las operaciones de grupo local).

Uso:
    .\build-msi.ps1 -QvdUsbHelperExePath C:\ruta\a\qvdusbhelper.exe -Version 4.4.0
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$QvdUsbHelperExePath,

	[Parameter(Mandatory=$true)]
	[string]$Version
)

$ErrorActionPreference = "Stop"

if (!(Test-Path $QvdUsbHelperExePath)) {
	throw "No existe $QvdUsbHelperExePath -- compila primero qvdusbhelper.exe (mismo build.ps1/CMake que ya usa el instalador normal)."
}

$wix = Get-Command wix -ErrorAction SilentlyContinue
if (!$wix) {
	throw "WiX Toolset no está instalado. Instalar con: dotnet tool install --global wix ; luego: wix extension add WixToolset.Util.wixext"
}

$outMsi = "$PSScriptRoot\QvdUsbHelper-$Version.msi"

Write-Host "Compilando $outMsi ..."

wix build "$PSScriptRoot\QvdUsbHelper.wxs" `
	-ext WixToolset.Util.wixext `
	-d QvdUsbHelperExePath="$QvdUsbHelperExePath" `
	-d QvdUsbHelperVersion="$Version" `
	-arch x64 `
	-out $outMsi

if ($LastExitCode -gt 0) {
	throw "wix build falló con status $LastExitCode"
}

Write-Host -ForegroundColor green "MSI generado: $outMsi"
Write-Host ""
Write-Host "Prueba de instalación silenciosa sugerida:"
Write-Host "  msiexec /i `"$outMsi`" /quiet /l*v install.log"
Write-Host ""
Write-Host "Prueba de desinstalación -- usar el ProductCode, NO la ruta al .msi:"
Write-Host "  (confirmado en la VM 502: 'msiexec /x <ruta.msi>' dejó el producto"
Write-Host "   registrado como instalado y el servicio corriendo -- reinstaló en"
Write-Host "   vez de desinstalar. 'msiexec /x {ProductCode}' sí funcionó limpio.)"
Write-Host "  `$code = (Get-Package -Name 'QVD USB Helper').FastPackageReference"
Write-Host "  msiexec /x `$code /quiet /l*v uninstall.log"
