<#
Deja el bundle de nxproxy (<Dir>\bin) listo para empaquetar:
  - quita bin\VERSION (es la ficha de procedencia de external\nx, no del paquete);
  - quita los símbolos de depuración (strip de GNU binutils, objetivo
    pei-x86-64) de nxproxy.exe y de las cyg*.dll que los lleven: el
    cygXcomp-3.dll de Cygwin64 (nxcomp 3.5.99.26) pasa de ~14,7 MB a ~2 MB;
  - comprueba que nxproxy.exe sigue arrancando (nxproxy -v).

Quitar símbolos invalida la firma Authenticode que tuviera el fichero: por eso
bin\nxproxy.exe va en el lote a firmar.

strip: $env:QVD_STRIP, o el de Cygwin (C:\cygwin64\bin\strip.exe), o el de
Strawberry Perl (MinGW-w64), que ya hace falta para compilar OpenSSL.

Uso:
    .\strip-nx.ps1 -Dir C:\stage\qvd-client-nousbip
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$Dir
)

$ErrorActionPreference = "Stop"

$strip = $env:QVD_STRIP
if (!$strip) {
	$strip = @("C:\cygwin64\bin\strip.exe", "C:\Strawberry\c\bin\strip.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (!$strip) { throw "No encuentro strip (binutils); indicar QVD_STRIP" }
$objdump = Join-Path (Split-Path $strip) "objdump.exe"

$bin = "$Dir\bin"
Remove-Item "$bin\VERSION" -ErrorAction SilentlyContinue

# binutils puede avisar por stderr: se juzga por $LastExitCode
$ErrorActionPreference = "Continue"
foreach ($f in Get-ChildItem $bin -File -Include *.exe, *.dll -Recurse) {
	$debug = & $objdump -h $f.FullName | Select-String '\.debug'
	if (!$debug) { continue }
	$before = $f.Length
	$pe = [IO.File]::ReadAllBytes($f.FullName)
	$coff = [BitConverter]::ToInt32($pe, 0x3c) + 4
	$stamp = [BitConverter]::ToUInt32($pe, $coff + 4)
	& $strip --strip-debug $f.FullName 2>&1 | Out-Null
	if ($LastExitCode -gt 0) { throw "strip falló en $($f.FullName)" }
	# strip pone la fecha actual en TimeDateStamp (y recalcula CheckSum): se
	# deja la fecha original y CheckSum a 0 para que el resultado sea siempre
	# el mismo (la firma Authenticode vuelve a rellenar CheckSum).
	$pe = [IO.File]::ReadAllBytes($f.FullName)
	[BitConverter]::GetBytes($stamp).CopyTo($pe, $coff + 4)
	[BitConverter]::GetBytes([uint32]0).CopyTo($pe, $coff + 20 + 64)
	[IO.File]::WriteAllBytes($f.FullName, $pe)
	$after = (Get-Item $f.FullName).Length
	Write-Host ("strip {0}: {1:N0} -> {2:N0} bytes" -f $f.Name, $before, $after)
}

# por cmd: con ErrorActionPreference=Stop, PowerShell 5 convierte el stderr de un nativo en error
$v = cmd /c "`"$bin\nxproxy.exe`" -v 2>&1" | Out-String
if ($v -notmatch 'NXPROXY - Version') { throw "nxproxy.exe no arranca tras strip: $v" }
Write-Host "nxproxy tras strip: $(($v -split "`n" | Select-String 'Version' | Select-Object -First 1).ToString().Trim())"
