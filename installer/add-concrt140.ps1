<#
vcxsrv\msvcp140.dll importa concrt140.dll, que el VcXsrv instalado no trae y
un Windows limpio tampoco (la cargan vcxsrv\swrast_dri.dll y vcxsrv\xlaunch.exe).
Copia el concrt140.dll x64 original de Microsoft (Redist de VS2019, o el
directorio de QVD_CONCRT_DIR) a <Dir>\vcxsrv, tras comprobar su firma.

Uso:
    .\add-concrt140.ps1 -Dir C:\stage\qvd-client-usbip
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$Dir
)

$ErrorActionPreference = "Stop"

$src = $env:QVD_CONCRT_DIR
if (!$src) {
	$redist = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2019\*\VC\Redist\MSVC\*\x64\Microsoft.VC142.CRT\concrt140.dll" -ErrorAction SilentlyContinue |
		Sort-Object FullName | Select-Object -Last 1
	if (!$redist) { throw "No se encuentra concrt140.dll en el Redist de VS2019; indicar QVD_CONCRT_DIR" }
	$src = $redist.DirectoryName
}
$dll = "$src\concrt140.dll"
$sig = Get-AuthenticodeSignature $dll
if ($sig.Status -ne "Valid" -or $sig.SignerCertificate.Subject -notmatch "^CN=Microsoft Corporation,") {
	throw "$dll no tiene una firma válida de Microsoft ($($sig.Status))"
}
Copy-Item $dll "$Dir\vcxsrv\concrt140.dll"
Write-Host "concrt140.dll $((Get-Item $dll).VersionInfo.FileVersion) (firmado por Microsoft) copiado a $Dir\vcxsrv"
