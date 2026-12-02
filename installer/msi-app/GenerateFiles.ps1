<#
Harvesta un directorio de staging (el que genera build.ps1 /
build-stage-nousbip.ps1: QVD_Client.exe + DLLs + windeployqt + pulseaudio +
vcxsrv + nx + translations) a un fragmento WiX (Files.wxs) con un
Directory/Component/File por cada fichero real, para no tener que mantener
la lista a mano cada vez que windeployqt cambia sus dependencias.

Cada Component usa un GUID determinista (hash MD5 de la ruta relativa) para
que builds sucesivos del mismo staging generen el mismo Component/File Id +
Guid — necesario para que las actualizaciones de MSI (mismo UpgradeCode)
sustituyan los ficheros en vez de duplicarlos.

Uso:
    .\GenerateFiles.ps1 -StageDir C:\stage\qvd-client-nousbip -OutFile Files.wxs
#>

param (
	[Parameter(Mandatory=$true)]
	[string]$StageDir,

	[Parameter(Mandatory=$true)]
	[string]$OutFile,

	# Debe coincidir con el Id del <Directory> raíz declarado en App.wxs
	# (INSTALLFOLDER) para que los ComponentRef encajen.
	[string]$RootDirectoryId = "INSTALLFOLDER"
)

$ErrorActionPreference = "Stop"

if (!(Test-Path $StageDir)) {
	throw "No existe el directorio de staging: $StageDir"
}

$StageDir = (Resolve-Path $StageDir).Path.TrimEnd("\")

function New-DeterministicGuid([string]$Seed) {
	$md5 = [System.Security.Cryptography.MD5]::Create()
	$hash = $md5.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($Seed))
	# RFC4122-ish: fuerza los nibbles de versión/variante para que sea un GUID válido.
	$hash[6] = ($hash[6] -band 0x0F) -bor 0x30
	$hash[8] = ($hash[8] -band 0x3F) -bor 0x80
	return [System.Guid]::new($hash).ToString().ToUpperInvariant()
}

function New-SafeId([string]$Text) {
	# WiX Id: solo [A-Za-z0-9_.], no puede empezar con dígito, max 72 chars.
	$safe = ($Text -replace '[^A-Za-z0-9_\.]', '_')
	if ($safe -match '^[0-9]') { $safe = "_$safe" }
	if ($safe.Length -gt 60) {
		$hash = (New-DeterministicGuid $Text) -replace '-', ''
		$safe = $safe.Substring(0, 40) + "_" + $hash.Substring(0, 8)
	}
	return $safe
}

# --- Recorre el árbol y construye la jerarquía de <Directory> ---

$allFiles = Get-ChildItem -Path $StageDir -Recurse -File
Write-Host "Harvesting $($allFiles.Count) ficheros bajo $StageDir ..."

# dirMap: ruta relativa de carpeta ("" = raíz) -> Id de <Directory> WiX
$dirMap = @{ "" = $RootDirectoryId }
$dirChildren = @{}   # ruta relativa de carpeta padre -> lista de (nombre, rutaHija)

foreach ($f in $allFiles) {
	$relPath = $f.FullName.Substring($StageDir.Length + 1)
	$relDir = Split-Path -Parent $relPath
	if ($null -eq $relDir) { $relDir = "" }

	$parts = @()
	if ($relDir -ne "") { $parts = $relDir -split '\\' }

	$acc = ""
	for ($i = 0; $i -lt $parts.Count; $i++) {
		$parent = $acc
		$acc = if ($acc -eq "") { $parts[$i] } else { "$acc\$($parts[$i])" }
		if (-not $dirMap.ContainsKey($acc)) {
			$dirMap[$acc] = New-SafeId "DIR_$acc"
			if (-not $dirChildren.ContainsKey($parent)) { $dirChildren[$parent] = @() }
			if ($dirChildren[$parent] -notcontains $acc) {
				$dirChildren[$parent] += $acc
			}
		}
	}
}

function Write-DirectoryXml([string]$relDir, [int]$indent) {
	$pad = "  " * $indent
	$xml = ""
	if ($dirChildren.ContainsKey($relDir)) {
		foreach ($child in ($dirChildren[$relDir] | Sort-Object)) {
			$name = Split-Path -Leaf $child
			$id = $dirMap[$child]
			$inner = Write-DirectoryXml $child ($indent + 1)
			if ($inner -eq "") {
				$xml += "$pad<Directory Id=`"$id`" Name=`"$name`" />`n"
			} else {
				$xml += "$pad<Directory Id=`"$id`" Name=`"$name`">`n$inner$pad</Directory>`n"
			}
		}
	}
	return $xml
}

$directoriesXml = Write-DirectoryXml "" 3

# --- Componentes (un fichero por componente, patrón heat.exe estándar) ---

$componentsXml = ""
$componentRefsXml = ""

foreach ($f in ($allFiles | Sort-Object FullName)) {
	$relPath = $f.FullName.Substring($StageDir.Length + 1)
	$relDir = Split-Path -Parent $relPath
	if ($null -eq $relDir) { $relDir = "" }
	$dirId = $dirMap[$relDir]

	$compId = New-SafeId "cmp_$relPath"
	$fileId = New-SafeId "file_$relPath"
	$guid = New-DeterministicGuid "qvd-client-nousbip/$relPath"
	$fileName = $f.Name
	$src = $f.FullName

	$componentsXml += @"
    <DirectoryRef Id="$dirId">
      <Component Id="$compId" Guid="$guid">
        <File Id="$fileId" Source="$src" Name="$fileName" KeyPath="yes" />
      </Component>
    </DirectoryRef>
"@
	$componentsXml += "`n"
	$componentRefsXml += "      <ComponentRef Id=`"$compId`" />`n"
}

$fragment = @"
<?xml version="1.0" encoding="UTF-8"?>
<!--
  GENERADO por GenerateFiles.ps1 — NO editar a mano, se regenera en cada
  build a partir del staging real (evita que la lista de ficheros diverja
  de lo que windeployqt/build-stage-nousbip.ps1 producen).
-->
<Wix xmlns="http://wixtoolset.org/schemas/v4/wxs">
  <!--
    Solo las subcarpetas DEBAJO de INSTALLFOLDER (translations\, platforms\,
    etc.) — INSTALLFOLDER y toda su cadena de padres (LocalAppDataFolder >
    Programs > QVDProject > QVD Client) se declaran en App.wxs, no aquí,
    para no duplicar Ids de Directory entre los dos ficheros.
  -->
  <Fragment>
    <DirectoryRef Id="$RootDirectoryId">
$directoriesXml
    </DirectoryRef>
  </Fragment>

  <Fragment>
$componentsXml
    <ComponentGroup Id="StagedFiles">
$componentRefsXml
    </ComponentGroup>
  </Fragment>
</Wix>
"@

Set-Content -Path $OutFile -Value $fragment -Encoding UTF8
Write-Host -ForegroundColor green "Generado $OutFile ($($allFiles.Count) ficheros, $($dirMap.Count - 1) carpetas)"
