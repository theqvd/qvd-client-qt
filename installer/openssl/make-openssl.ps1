<#
Compila OpenSSL 1.1.1w (última 1.1.x; Qt 5.15 no admite 3.x) con VS2019 x64,
enlazada contra VCRUNTIME140 (/MD), para sustituir las DLL de terceros que
traía Qt\Tools\OpenSSL (importaban MSVCR100.dll, que Windows no trae).

Genera libssl-1_1-x64.dll y libcrypto-1_1-x64.dll, los nombres que busca
Qt 5.15 en tiempo de ejecución, y comprueba con dumpbin que solo importan
DLL del sistema o VCRUNTIME140.

Requisitos: VS2019 (BuildTools o Community), Strawberry Perl y NASM en el PATH.

Uso:
    .\make-openssl.ps1 -OutDir C:\openssl-1.1.1w
#>

param (
	[string]$OutDir = "C:\openssl-1.1.1w",
	[string]$WorkDir = "$env:TEMP\qvd-openssl-build"
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$Version = "1.1.1w"
$Url = "https://www.openssl.org/source/openssl-$Version.tar.gz"
# sha256 publicado en https://www.openssl.org/source/openssl-1.1.1w.tar.gz.sha256
$Sha256 = "cf3098950cb4d853ad95c0841f1f9c6d3dc102dccfcacd521d93925208b76ac8"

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
foreach ($tool in "perl", "nasm", "nmake", "dumpbin") {
	if (!(Get-Command $tool -ErrorAction SilentlyContinue)) { throw "Falta $tool en el PATH" }
}

New-Item -ItemType Directory -Force $WorkDir, $OutDir | Out-Null
$Tarball = "$WorkDir\openssl-$Version.tar.gz"
if (!(Test-Path $Tarball)) {
	Write-Host "Descargando $Url..."
	Invoke-WebRequest $Url -OutFile $Tarball -UseBasicParsing
}
$hash = (Get-FileHash $Tarball -Algorithm SHA256).Hash.ToLower()
if ($hash -ne $Sha256) { throw "sha256 de $Tarball no coincide: $hash (esperado $Sha256)" }

$Src = "$WorkDir\openssl-$Version"
if (Test-Path $Src) { Remove-Item -Recurse -Force $Src }
tar -xzf $Tarball -C $WorkDir
if ($LastExitCode -gt 0) { throw "tar falló con status $LastExitCode" }

Push-Location $Src
try {
	# Vía cmd: nmake escribe su banner por stderr y con ErrorActionPreference=Stop
	# PowerShell lo trataría como error.
	cmd /c "perl Configure VC-WIN64A --prefix=`"$WorkDir\install`" > `"$OutDir\configure.log`" 2>&1"
	if ($LastExitCode -gt 0) { throw "Configure falló con status $LastExitCode (ver $OutDir\configure.log)" }
	cmd /c "nmake > `"$OutDir\nmake.log`" 2>&1"
	if ($LastExitCode -gt 0) { throw "nmake falló con status $LastExitCode (ver $OutDir\nmake.log)" }
	cmd /c "nmake test > `"$OutDir\nmake-test.log`" 2>&1"
	Get-Content "$OutDir\nmake-test.log" -Tail 6
	if ($LastExitCode -gt 0) { throw "nmake test falló con status $LastExitCode (ver $OutDir\nmake-test.log)" }
	Copy-Item libssl-1_1-x64.dll, libcrypto-1_1-x64.dll $OutDir
} finally {
	Pop-Location
}

foreach ($dll in "libssl-1_1-x64.dll", "libcrypto-1_1-x64.dll") {
	$p = "$OutDir\$dll"
	$deps = dumpbin /dependents $p
	$hdr = dumpbin /headers $p
	if (!($hdr -match "8664 machine \(x64\)")) { throw "$dll no es x64" }
	if ($deps -match "(?i)msvcr\d+\.dll|msvcp\d+\.dll") { throw "$dll importa un runtime de VC++ antiguo" }
	Write-Host "== $dll"
	$deps | Where-Object { $_ -match "\.dll" } | ForEach-Object { Write-Host $_.Trim() }
}
Get-FileHash "$OutDir\*.dll" -Algorithm SHA256 | ForEach-Object { "$($_.Hash.ToLower())  $(Split-Path -Leaf $_.Path)" } | Set-Content "$OutDir\SHA256SUMS"
Write-Host "OpenSSL $Version listo en $OutDir"
