<#
Comprueba que cada .exe/.dll de un directorio de staging solo importa DLL que
(a) van en el propio paquete (en la misma carpeta, salvo los plugins de Qt), (b) son de Windows (System32, api-ms-win-*,
ext-ms-*) o (c) son, p. ej., de Qt/VC++ y están en el paquete. Los runtimes
de Visual C++ (msvcr*, msvcp*, vcruntime*, concrt*, vcomp*, mfc*) NUNCA se
dan por buenos desde System32: un Windows limpio no los trae.

Sale con status 1 si algún import no se resuelve (los de carga diferida solo avisan). Pensado para ejecutarse
sobre el staging antes de empaquetar (stage-*.ps1 lo llaman).

Uso:
    .\check-deps.ps1 -Dir C:\stage\qvd-client-usbip [-Report deps.tsv]
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$Dir,

	[string]$Report

)

$ErrorActionPreference = "Stop"

$VCVarsAll = "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if (!(Test-Path $VCVarsAll)) {
	$VCVarsAll = "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat"
}
if (!(Get-Command dumpbin -ErrorAction SilentlyContinue)) {
	cmd /c "`"$VCVarsAll`" x64 && set" | ForEach-Object {
		if ($_ -match "^(.*?)=(.*)$") { Set-Content "env:\$($matches[1])" $matches[2] }
	}
}

$Dir = (Resolve-Path $Dir).Path
$Files = Get-ChildItem -Recurse -File -Path $Dir -Include *.exe, *.dll
$InPackage = @{}
foreach ($f in $Files) { $InPackage[$f.Name.ToLower()] = $true }
# Un .exe lanzado como proceso aparte (vcxsrv, pulseaudio, nxproxy...) solo
# busca sus DLL en su propia carpeta y en System32, no en la raíz del paquete.
$InDir = @{}
foreach ($f in $Files) { $InDir["$($f.DirectoryName.ToLower())|$($f.Name.ToLower())"] = $true }

$Sys = "$env:SystemRoot\System32"
$Runtime = '^(msvcr\d+|msvcp\d+|vcruntime|concrt|vcomp|mfc\d*|atl\d+)'
$QtPlugin = '^(bearer|iconengines|imageformats|platforms|styles|translations|tls|generic|position|printsupport|sqldrivers)\\'
$rows = @()
$bad = 0
foreach ($f in $Files) {
	$out = dumpbin /nologo /dependents $f.FullName 2>&1
	if ($LastExitCode -ne 0) { continue }   # no es un PE
	$delay = $false
	foreach ($l in $out) {
		if ($l -match 'delay load dependencies') { $delay = $true; continue }
		if ($l -notmatch '^\s+(\S+\.dll)\s*$') { continue }
		$dep = $Matches[1].ToLower()
		$rel = $f.FullName.Substring($Dir.Length + 1)
		if ($InDir.ContainsKey("$($f.DirectoryName.ToLower())|$dep")) { $st = "paquete" }
		elseif ($InDir.ContainsKey("$($Dir.ToLower())|$dep") -and $rel -match $QtPlugin) { $st = "paquete (raíz; plugin de Qt en el proceso de la app)" }
		elseif ($InPackage.ContainsKey($dep))           { $st = "paquete (otra carpeta; REVISAR si es un proceso aparte)" }
		elseif ($dep -match '^(api|ext)-ms-')            { $st = "sistema (api-set)" }
		elseif ($dep -match $Runtime)                    { $st = "FALTA (runtime VC++ fuera del paquete)"; $bad++ }
		elseif (Test-Path "$Sys\$dep")                   { $st = "sistema" }
		else                                             { $st = "FALTA"; $bad++ }
		# Import de carga diferida: solo falla si el código llega a usarlo.
		if ($delay -and $st -match "^FALTA") { $st = "AVISO carga diferida sin resolver"; $bad-- }
		$rows += "$rel`t$dep`t$st"
	}
}
if ($Report) { $rows | Set-Content $Report -Encoding UTF8 }
$rows | Where-Object { $_ -match "`t(FALTA|AVISO|paquete \(otra)" } | ForEach-Object { Write-Host $_ }
Write-Host ("{0} ficheros revisados, {1} imports sin resolver" -f $Files.Count, $bad)
Write-Host ("{0} imports resueltos solo en otra carpeta del paquete (ver el informe)" -f @($rows | Where-Object { $_ -match "otra carpeta" }).Count)
if ($bad -gt 0) { exit 1 }
