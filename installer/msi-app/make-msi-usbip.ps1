<#
Orquesta el MSI completo "con USBIP" (hermano de #131): harvesta el staging
con GenerateFiles.ps1 y compila App-usbip.wxs + Files.wxs con WiX Toolset v5.

Requiere, en la máquina de destino, instalar TAMBIÉN por separado
installer/msi/qvd-usbhelper-<ver>.msi (#119, per-machine, con elevación) --
ver nota en App-usbip.wxs. Sin ese MSI instalado, la app arranca y funciona
igual, pero la redirección USB fallará silenciosamente (no hay servicio al
otro lado del named pipe).

Uso:
    .\stage-usbip.ps1 -StageDir C:\stage\qvd-client-usbip
    .\make-msi-usbip.ps1 -StageDir C:\stage\qvd-client-usbip -Version 4.4.0
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$StageDir,

	[Parameter(Mandatory=$true)]
	[string]$Version
)

$ErrorActionPreference = "Stop"

if (!(Test-Path $StageDir)) {
	throw "No existe $StageDir -- ejecuta primero stage-usbip.ps1."
}

$wix = Get-Command wix -ErrorAction SilentlyContinue
if (!$wix) {
	throw "WiX Toolset no está instalado. Instalar con: dotnet tool install --tool-path <dir> wix --version 5.0.2 ; luego: wix extension add WixToolset.Util.wixext/5.0.2"
}

$filesWxs = "$PSScriptRoot\Files.generated.wxs"

Write-Host "Harvestando staging..."
& "$PSScriptRoot\GenerateFiles.ps1" -StageDir $StageDir -OutFile $filesWxs -RootDirectoryId "INSTALLFOLDER"

$outMsi = "$PSScriptRoot\qvd-client-usbip-$Version.msi"

Write-Host "Compilando $outMsi ..."
wix build "$PSScriptRoot\App-usbip.wxs" $filesWxs `
	-d QvdClientVersion="$Version" `
	-ext WixToolset.Util.wixext `
	-arch x64 `
	-out $outMsi

if ($LastExitCode -gt 0) {
	throw "wix build falló con status $LastExitCode"
}

Write-Host -ForegroundColor green "MSI generado: $outMsi"
Write-Host ""
Write-Host "IMPORTANTE: esta MSI por sí sola NO activa la redirección USB."
Write-Host "Falta instalar además installer\msi\qvd-usbhelper-<ver>.msi (#119),"
Write-Host "una vez, per-machine, con elevación -- ver App-usbip.wxs."
Write-Host ""
Write-Host "Instalación silenciosa (per-user, sin admin) sugerida:"
Write-Host "  msiexec /i `"$outMsi`" /quiet /l*v install.log"
Write-Host ""
Write-Host "Desinstalación -- usar el ProductCode, NO la ruta al .msi"
Write-Host "  (mismo hallazgo que en installer/msi/make-msi.ps1 para #119):"
Write-Host "  `$code = (Get-Package -Name 'QVD Client (USBIP)').FastPackageReference"
Write-Host "  msiexec /x `$code /quiet /l*v uninstall.log"
