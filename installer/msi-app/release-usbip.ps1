<#
Receta reproducible del cliente QVD para Windows CON USB: portable .zip (con
qvdusbhelper.exe), qvd-client-usbip-<Version>.msi (app, per-user) y
qvd-usbhelper-<Version>.msi (servicio QvdUsbHelper, per-machine), sin firmar,
desde un checkout git limpio. Hermano de release-nousbip.ps1.

    .\installer\msi-app\release-usbip.ps1 -Version 5.2.1 -OutDir C:\out\5.2.1-usbip

La redirección USB necesita además usbipd-win en el equipo (con privilegios);
no va en ningún paquete.

La versión es explícita (no depende de "git describe"). Requisitos en la
máquina de build: VS2019 (MSVC 14.29), Qt 5.15.2 msvc2019_64, CMake, Ninja,
WiX 5.0.2 + WixToolset.Util.wixext, OpenSSL 1.1.1w en C:\openssl-1.1.1w
(installer\openssl\make-openssl.ps1), "C:\Program Files (x86)\QVD Client"
con pulseaudio, vcxsrv y win-sftp-server.exe, y external\nx con nxproxy.
La firma se hace después, sobre los binarios del staging (ver README.md).
#>
param (
	[Parameter(Mandatory=$true)]
	[ValidatePattern('^\d+\.\d+\.\d+$')]
	[string]$Version,
	[Parameter(Mandatory=$true)]
	[string]$OutDir,
	[string]$Build = "1",
	[switch]$AllowDirty = $false
)

$ErrorActionPreference = "Stop"
$RepoRoot = Resolve-Path "$PSScriptRoot\..\.."

Push-Location $RepoRoot
$commit = (git rev-parse HEAD).Trim()
$dirty = git status --porcelain --untracked-files=no
Pop-Location
if ($dirty -and !$AllowDirty) { throw "El checkout tiene cambios sin commit:`n$dirty" }

$v = $Version.Split(".")
$Env:QVD_VERSION_MAJOR    = $v[0]
$Env:QVD_VERSION_MINOR    = $v[1]
$Env:QVD_VERSION_REVISION = $v[2]
$Env:QVD_VERSION          = $Version
$Env:QVD_VERSION_FULL     = $Version
$Env:QVD_BUILD            = $Build
$Env:QVD_OFFICIAL_RELEASE = 1
$Env:GIT_COMMIT           = $commit
Remove-Item Env:QVD_PRERELEASE -ErrorAction SilentlyContinue
Remove-Item Env:QVD_DEV_RELEASE -ErrorAction SilentlyContinue

if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Path $OutDir | Out-Null
$stage = "$OutDir\stage"
$buildDir = "$OutDir\build"

Write-Host "== QVD Client $Version (build $Build), commit $commit"
& "$PSScriptRoot\stage-usbip.ps1" -StageDir $stage -BuildDir $buildDir
# qvdusbhelper.exe aparte: va en el portable y en el MSI del servicio, no en el MSI de la app
$helperDir = "$OutDir\helper"
New-Item -ItemType Directory -Path $helperDir | Out-Null
Copy-Item "$buildDir\qvdusbhelper.exe" "$helperDir\"

$fv = (Get-Item "$stage\QVD_Client.exe").VersionInfo.FileVersion
if ($fv -notlike "$Version*") { throw "QVD_Client.exe tiene FileVersion '$fv', se esperaba $Version" }

Write-Host "== Portable"
$portable = "$OutDir\portable"
Copy-Item $stage $portable -Recurse
Copy-Item "$helperDir\qvdusbhelper.exe" "$portable\"
New-Item -ItemType Directory -Path "$portable\Data" -Force | Out-Null
New-Item -ItemType File -Path "$portable\Data\.keep" -Force | Out-Null
$zip = "$OutDir\qvd-client-portable-$Version.zip"
# Entradas con "/" (Compress-Archive y ZipFile.CreateFromDirectory de
# PowerShell 5.1 las guardan con "\", fuera del estándar zip)
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$za = [IO.Compression.ZipFile]::Open($zip, 'Create')
Get-ChildItem $portable -Recurse -File | ForEach-Object {
	$rel = $_.FullName.Substring($portable.Length + 1).Replace('\', '/')
	[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $_.FullName, $rel)
}
$za.Dispose()
Remove-Item $portable -Recurse -Force

Write-Host "== MSI de la app"
& "$PSScriptRoot\make-msi-usbip.ps1" -StageDir $stage -Version $Version
Move-Item "$PSScriptRoot\qvd-client-usbip-$Version.msi" "$OutDir\" -Force
Write-Host "== MSI del servicio QvdUsbHelper"
& "$PSScriptRoot\..\msi\make-msi.ps1" -QvdUsbHelperExePath "$helperDir\qvdusbhelper.exe" -Version $Version
Move-Item "$PSScriptRoot\..\msi\QvdUsbHelper-$Version.msi" "$OutDir\qvd-usbhelper-$Version.msi" -Force

Get-ChildItem "$OutDir\*.zip","$OutDir\*.msi" | ForEach-Object {
	"$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $($_.Name)"
} | Set-Content -Encoding ascii "$OutDir\SHA256SUMS"
Set-Content -Encoding ascii "$OutDir\BUILDINFO.txt" "version=$Version`nbuild=$Build`ncommit=$commit`nfileversion=$fv"
Get-Content "$OutDir\SHA256SUMS"
Write-Host -ForegroundColor green "Hecho: $OutDir"
