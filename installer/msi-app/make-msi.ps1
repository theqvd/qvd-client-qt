<#
Orquesta el MSI completo "sin USBIP" (#131): harvesta el staging con
GenerateFiles.ps1 y compila App.wxs + Files.wxs con WiX Toolset v5.

Uso:
    .\stage-nousbip.ps1 -StageDir C:\stage\qvd-client-nousbip
    .\make-msi.ps1 -StageDir C:\stage\qvd-client-nousbip -Version 4.4.0
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$StageDir,

	[Parameter(Mandatory=$true)]
	[string]$Version
)

$ErrorActionPreference = "Stop"

if (!(Test-Path $StageDir)) {
	throw "No existe $StageDir -- ejecuta primero build-stage-nousbip.ps1."
}

$wix = Get-Command wix -ErrorAction SilentlyContinue
if (!$wix) {
	throw "WiX Toolset no está instalado. Instalar con: dotnet tool install --tool-path <dir> wix --version 5.0.2 ; luego: wix extension add WixToolset.Util.wixext/5.0.2"
}

$filesWxs = "$PSScriptRoot\Files.generated.wxs"

Write-Host "Harvestando staging..."
& "$PSScriptRoot\GenerateFiles.ps1" -StageDir $StageDir -OutFile $filesWxs -RootDirectoryId "INSTALLFOLDER"

$outMsi = "$PSScriptRoot\qvd-client-nousbip-$Version.msi"

Write-Host "Compilando $outMsi ..."
wix build "$PSScriptRoot\App.wxs" $filesWxs `
	-d QvdClientVersion="$Version" `
	-ext WixToolset.Util.wixext `
	-arch x64 `
	-out $outMsi

if ($LastExitCode -gt 0) {
	throw "wix build falló con status $LastExitCode"
}

Write-Host -ForegroundColor green "MSI generado: $outMsi"
Write-Host ""
Write-Host "Instalación silenciosa (per-user, sin admin) sugerida:"
Write-Host "  msiexec /i `"$outMsi`" /quiet /l*v install.log"
Write-Host ""
Write-Host "Desinstalación -- usar el ProductCode, NO la ruta al .msi"
Write-Host "  (mismo hallazgo que en installer/msi/make-msi.ps1 para #119):"
Write-Host "  `$code = (Get-Package -Name 'QVD Client').FastPackageReference"
Write-Host "  msiexec /x `$code /quiet /l*v uninstall.log"
