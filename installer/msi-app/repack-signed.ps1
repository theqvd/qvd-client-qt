<#
Reempaqueta una salida de release-nousbip.ps1 / release-usbip.ps1 con
binarios firmados: copia el árbol -SignedDir encima de stage\ (y
qvdusbhelper.exe en helper\, si viene) y vuelve a generar el portable, los
MSI y SHA256SUMS. Solo sustituye ficheros que ya existen en el staging.

    .\installer\msi-app\repack-signed.ps1 -OutDir C:\out\5.2.1 -Variant nousbip -Version 5.2.1 -SignedDir C:\firmados

-SignedDir tiene la misma estructura que el paquete (bin\nxproxy.exe dentro
de bin\). Quién comprueba que cada firmado es el original con firma es quien
prepara -SignedDir (finalizar-513.sh).
#>
param (
	[Parameter(Mandatory=$true)] [string]$OutDir,
	[Parameter(Mandatory=$true)] [ValidateSet("nousbip","usbip")] [string]$Variant,
	[Parameter(Mandatory=$true)] [ValidatePattern('^\d+\.\d+\.\d+$')] [string]$Version,
	[Parameter(Mandatory=$true)] [string]$SignedDir
)

$ErrorActionPreference = "Stop"
$stage = "$OutDir\stage"
$helper = "$OutDir\helper\qvdusbhelper.exe"
$SignedDir = (Resolve-Path $SignedDir).Path.TrimEnd('\')

$n = 0
Get-ChildItem $SignedDir -Recurse -File | ForEach-Object {
	$rel = $_.FullName.Substring($SignedDir.Length + 1)
	if ($rel -eq "qvdusbhelper.exe" -and $Variant -eq "usbip") { Copy-Item $_.FullName $helper -Force; $n++; return }
	if (!(Test-Path "$stage\$rel")) { throw "$rel no está en el staging" }
	Copy-Item $_.FullName "$stage\$rel" -Force; $n++
}
Write-Host "sustituidos: $n"

if ($Variant -eq "usbip") { $zipName = "qvd-client-portable-$Version.zip" } else { $zipName = "qvd-client-portable-nousbip-$Version.zip" }
$portable = "$OutDir\portable"
if (Test-Path $portable) { Remove-Item $portable -Recurse -Force }
Copy-Item $stage $portable -Recurse
if ($Variant -eq "usbip") { Copy-Item $helper "$portable\" }
New-Item -ItemType Directory -Path "$portable\Data" -Force | Out-Null
New-Item -ItemType File -Path "$portable\Data\.keep" -Force | Out-Null
$zip = "$OutDir\$zipName"
Remove-Item $zip -ErrorAction SilentlyContinue
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$za = [IO.Compression.ZipFile]::Open($zip, 'Create')
Get-ChildItem $portable -Recurse -File | ForEach-Object {
	$rel = $_.FullName.Substring($portable.Length + 1).Replace('\', '/')
	[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $_.FullName, $rel)
}
$za.Dispose()
Remove-Item $portable -Recurse -Force

if ($Variant -eq "usbip") {
	& "$PSScriptRoot\make-msi-usbip.ps1" -StageDir $stage -Version $Version
	Move-Item "$PSScriptRoot\qvd-client-usbip-$Version.msi" "$OutDir\" -Force
	& "$PSScriptRoot\..\msi\make-msi.ps1" -QvdUsbHelperExePath $helper -Version $Version
	Move-Item "$PSScriptRoot\..\msi\QvdUsbHelper-$Version.msi" "$OutDir\qvd-usbhelper-$Version.msi" -Force
} else {
	& "$PSScriptRoot\make-msi.ps1" -StageDir $stage -Version $Version
	Move-Item "$PSScriptRoot\qvd-client-nousbip-$Version.msi" "$OutDir\" -Force
}

Get-ChildItem "$OutDir\*.zip","$OutDir\*.msi" | ForEach-Object {
	"$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $($_.Name)"
} | Set-Content -Encoding ascii "$OutDir\SHA256SUMS"
Get-Content "$OutDir\SHA256SUMS"
