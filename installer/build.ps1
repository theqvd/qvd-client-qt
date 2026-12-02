
param (
	[switch]$Verbose=$false,
	[switch]$NoUpload=$false,
	# PROTOTYPE (#121): build a self-contained, no-installer .zip instead of
	# the QtIFW .exe. Reuses the exact same compile + "data" staging steps as
	# the normal build; only what happens to that staging folder differs.
	[switch]$Portable=$false
)


$ErrorActionPreference = "Stop"
$VCVarsAll = "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat"
$FilesPath = "C:\Program Files (x86)\QVD Client"
$ExtFiles  = "${PSScriptRoot}\..\external"
$TimestampServer = "http://timestamp.sectigo.com"
$CertificateThumbprint = "4EC4BC69CAF66CFFB8EA1245E12C4C4291A887DB" # SSL.com code signing
$CertificateThumbprint = "77084494d76d635a8700a6405a9adb8781604522" # SSL.com EV code signing -- Yubikey needed



$Certificate = Get-ChildItem cert:\CurrentUser\My -CodeSigningCert | Where-Object { $_.Thumbprint -eq "$CertificateThumbprint" }

if ( !$Certificate -and !$NoSign ) {
	Throw "Failed to find certificate $CertificateThumbprint"
}

$TODAY = Get-Date -Format "yyyy-MM-dd"


function Invoke-BatchFile
{
   param([string]$Path, [string]$Parameters)

   $tempFile = [IO.Path]::GetTempFileName()

	Write-Host "Path is $Path"

   ## Store the output of cmd.exe.  We also ask cmd.exe to output
   ## the environment table after the batch file completes
   cmd.exe /c " `"$Path`" $Parameters && set > `"$tempFile`" "

   ## Go through the environment variables in the temp file.
   ## For each of them, set the variable in our local environment.
   Get-Content $tempFile | Foreach-Object {
       if ($_ -match "^(.*?)=(.*)$")
       {
           Set-Content "env:\$($matches[1])" $matches[2]
       }
   }

   Remove-Item $tempFile
}

function New-TemporaryDirectory {
  $parent = [System.IO.Path]::GetTempPath()
  do {
    $name = [System.IO.Path]::GetRandomFileName()
    $item = New-Item -Path $parent -Name $name -ItemType "directory" -ErrorAction SilentlyContinue
  } while (-not $item)
  return $Item.FullName
}

function Sign {
	param([string]$Path)

	$relpath = Get-Item $Path | Resolve-Path -Relative

	Write-Host -NoNewLine "Signing $relpath... "

	$sign_info = Get-AuthenticodeSignature $Path

	if ( $sign_info.Status -ne "Valid" ) {
		$signed = 0
		$retries = 0

		# This nonsense is here because for some reason often we get:
		#  | The process cannot access the file '...qvd-client-installer-4.2.0-rc1-11-g0726d65-202.exe'
		#  | because it is being used by another process.
		#
		# This is weird because the name is new and unique -- the build number increments every time.
		# Must be an antivirus or some such thing. So we just try again, and then it works.
		while(!$signed) {
			try {
				$sign_info = Set-AuthenticodeSignature $Path -Certificate $Certificate -HashAlgorithm SHA256 -TimestampServer $TimestampServer
				$signed = 1
			}
			catch {
				#Write-Host "Exception"
				#$PSItem.InvocationInfo | Format-List *

				Write-Host -NoNewLine ", retrying"
				$retries = $retries + 1
				if ( $retries > 10 ) {
					throw "Retry count exceeded"
				}

				Start-Sleep -Milliseconds 250
			}
		}

		if ( $sign_info.Status -eq "Valid" ) {
			Write-Host -ForegroundColor green "Done."
		} else {
			Write-Host -ForegroundColor red "Error! Signature status is $sign_info.Status"
		}
	} else {
		Write-Host -ForegroundColor cyan "Already signed."
	}

	return $sign_info
}

function Header {
	param([string]$Label)

	$W = (Get-Host).UI.RawUI.WindowSize.Width
	$HDR = " " * $W
	$Padding = " " * ($W/2 - $Label.length / 2)
	$Padding2 = " " * ($W - $Padding.length - $Label.length)

	Write-Host ""
	Write-Host -ForegroundColor white -BackgroundColor blue $HDR
	Write-Host -ForegroundColor white -BackgroundColor blue "${Padding}${Label}${Padding2}"
	Write-Host -ForegroundColor white -BackgroundColor blue $HDR

	# Sometimes (randomly) the next line gets the background color. Clear it.
	Write-Host -NoNewLine "$HDR`r"
}

function ReplaceVariables($InputFile, $OutputFile) {
	$data = Get-Content -Path $InputFile -Raw
	$data = $data -Replace "%QVD_VERSION_FULL%","$Env:QVD_VERSION_FULL"
	$data = $data -Replace "%QVD_VERSION%","$Env:QVD_VERSION"
	$data = $data -Replace "%QVD_RELEASE_DATE%","$TODAY"
	$junk = New-Item -Path $OutputFile -Value "$data" -ItemType File -Force
}

$QT_VER="5.15.2"
$QT_DIR="C:\Qt"
$use_mingw = 0
$MAKETOOL_ARGS = ""
$QT_COMPILER="msvc2019_64"
$MAKETOOL="ninja"

if ( $Verbose ) {
	$MAKETOOL_ARGS="-v"
}

if ( ! $Env:VCINSTALLDIR ) {
	# Import VC vars if not already done.
	Invoke-BatchFile "$VCVarsAll" "x64"
}

$QT_BIN_PATH="$QT_DIR\$QT_VER\$QT_COMPILER\bin"
#$COMPILER_BIN_PATH="$QT_DIR\Qt\Tools\COMPILER\bin"
$QT_INSTALLER_BIN_PATH="$QT_DIR\Tools\QtInstallerFramework\4.1\bin"
# OpenSSL 1.1.1w compilada con VS2019 (installer\openssl\make-openssl.ps1);
# la de Qt\Tools\OpenSSL importa MSVCR100.dll, que un Windows limpio no trae.
$SSL_BIN_PATH = if ($env:QVD_OPENSSL_DIR) { $env:QVD_OPENSSL_DIR } else { "C:\openssl-1.1.1w" }
foreach ($dll in "libssl-1_1-x64.dll","libcrypto-1_1-x64.dll") {
	if (!(Test-Path "$SSL_BIN_PATH\$dll")) { throw "Falta $SSL_BIN_PATH\$dll -- ejecutar installer\openssl\make-openssl.ps1" }
}
$WINDEPLOYQT="$QT_DIR\$QT_VER\msvc2019_64\bin\windeployqt.exe"

# This is where CMake will find the Qt5 .cmake config files
$Env:CMAKE_PREFIX_PATH="$QT_DIR\$QT_VER\msvc2019_64\lib\cmake\Qt5"
$env:PATH="$QT_BIN_PATH;$COMPILER_BIN_PATH;$QT_INSTALLER_BIN_PATH;$QT_DIR\Tools\QtCreator\bin;$env:PATH"


$git_ver = git describe HEAD --tags
$git_commit = git rev-parse HEAD

# Etiquetas "v4.3.0" o "QVD-4.3.0": se quita el prefijo.
$git_ver = $git_ver -replace '^(v|QVD-)',''

# git describe generates stuff like:
# 4.3.0-2-g4efb2d5
#
# 4.3.0 comes from the tag, v4.3.0
# 2 is the number of commits since the v4.3.0 tag
# g4efb2d5 is the git commit 4efb2d5

$ver_parts = $git_ver.Split(".")
$rev_parts = $ver_parts[2].Split("-")

$Env:QVD_VERSION_MAJOR    = $ver_parts[0]
$Env:QVD_VERSION_MINOR    = $ver_parts[1]
$Env:QVD_VERSION_REVISION = $rev_parts[0]
$Env:QVD_VERSION          = $ver_parts[0] + "." + $ver_parts[1] + "." + $rev_parts[0]
$Env:QVD_VERSION_FULL     = $git_ver

if ( ! $Env:BUILD_NUMBER ) {
	Write-Host "BUILD_NUMBER variable not set, using build counter"

	$build_file = "${PSScriptRoot}/build-num.txt"

	if ( ! (Test-Path "$build_file") ) {
		Write-Host "No build counter found, creating"
		Set-Content -Path "$build_file" -Value '1'
	}

	$build = [int](Get-Content -Path "$build_file")
	$build++

	Set-Content -Path "$build_file" -Value "$build"

	$Env:QVD_BUILD = $build
} else {
	# Get the build number from Hudson
	$Env:QVD_BUILD = $Env:BUILD_NUMBER
}

if ( $git_ver -match "^\d+\.\d+\.\d+$" ) {
	$Env:QVD_OFFICIAL_RELEASE=1
} elseif ($git_ver -match "\d+\.\d+\.\d+-\w+\d+$" ) {
	$Env:QVD_PRERELEASE=1
} else {
	$Env:QVD_DEV_RELEASE=1
}


Header "Starting build"

Write-Host -ForegroundColor blue -NoNewLine "Version  : "
Write-Host -NoNewLine "$git_ver ($Env:QVD_VERSION_MAJOR, $Env:QVD_VERSION_MINOR, $Env:QVD_VERSION_REVISION)"

if ( "$Env:QVD_OFFICIAL_RELEASE" ) {
	Write-Host " [release]"
} elseif ( "$Env:QVD_PRERELEASE" ) {
	Write-Host " [pre-release]"
} elseif ( "$Env:QVD_DEV_RELEASE" ) {
	Write-Host " [dev build]"
} else {
	Write-Host " [unknown!]"
	exit 1
}


Write-Host -ForegroundColor blue -NoNewLine "Commit   : "
Write-Host "$git_commit"

Write-Host -ForegroundColor blue -NoNewLine "Build    : "
Write-Host "$Env:QVD_BUILD"


if (!$NoSign) {
	$subj=$Certificate.Subject.Split(",")[0].Replace("CN=","").Replace('"','')
	$issuer=$Certificate.Issuer.Split(",")[0].Replace("CN=","").Replace('"','')
	$valid=$Certificate.NotAfter

	Write-Host -ForegroundColor blue -NoNewLine "Cert     : "
	Write-Host "$subj (Valid until $valid)"
	Write-Host -ForegroundColor blue -NoNewLine "Issued by: "
	Write-Host "$issuer"
	Write-Host ""
}

$build_dir = New-TemporaryDirectory
Set-Location -Path "$build_dir"

# msvc experiment:
# -D CMAKE_C_COMPILER=cl CMAKE_CXX_COMPILER=cl
# Ninja es un generador de una sola configuracion: sin CMAKE_BUILD_TYPE el
# build cae a Debug y enlaza los runtimes de depuracion (MSVCP140D, VCRUNTIME140D,
# Qt5Cored), que un Windows limpio no trae -> hay que fijar Release explicitamente.
cmake  "${PSScriptRoot}\..\qtclient" -G Ninja -DCMAKE_BUILD_TYPE=Release

if ( $LastExitCode -gt 0 ) {
	throw "cmake failed with status $LastExitCode !"
}

iex "$MAKETOOL $MAKETOOL_ARGS"
if ( $LastExitCode -gt 0 ) {
	throw "$MAKETOOL failed with status $LastExitCode !"
}


Header "Copying data"

Set-Location -Path "$PSScriptRoot"

if ( Test-Path "packages\com.qindel.qvd\data" ) {
	Remove-Item "packages\com.qindel.qvd\data" -Recurse -Force
}


$junk = New-Item -Path "packages\com.qindel.qvd"      -Name "data"         -ItemType Directory
$junk = New-Item -Path "packages\com.qindel.qvd\data" -Name "bin"          -ItemType Directory
$junk = New-Item -Path "packages\com.qindel.qvd\data" -Name "scripts"      -ItemType Directory
$junk = New-Item -Path "packages\com.qindel.qvd\data" -Name "translations" -ItemType Directory


$data = "packages\com.qindel.qvd\data"
$data_abspath = Resolve-Path -Path $data

Write-Host "Copying build files..."
Copy-Item -Path "..\LICENSE"                             -Destination "$data\LICENSE.txt"
Copy-Item -Path "$build_dir\gui\*.exe"                   -Destination "$data"
Copy-Item -Path "$build_dir\gui\i18n\*.qm"               -Destination "$data\translations\" -Recurse
Copy-Item -Path "$build_dir\libqvdclient\*.dll"          -Destination "$data"
# Privileged USB helper service (performs usbipd bind/unbind without UAC).
Copy-Item -Path "$build_dir\qvdusbhelper.exe"            -Destination "$data"

Write-Host "Copying dependencies..."
Copy-Item -Path "$FilesPath\pulseaudio"                  -Destination "$data" -Recurse
Copy-Item -Path "$FilesPath\vcxsrv"                      -Destination "$data" -Recurse
& "$PSScriptRoot\add-concrt140.ps1" -Dir "$data"
Copy-Item -Path "$ExtFiles\nx\*"                         -Destination "$data\bin\" -Recurse
& "$PSScriptRoot\strip-nx.ps1" -Dir "$data"
Copy-Item -Path "$FilesPath\win-sftp-server.exe"         -Destination "$data"
if (!$Portable) {
	# Redistributable installers only make sense for the elevated QtIFW
	# path (installMSI()/installVCRedist() in installscript.qs consume and
	# delete them). A portable build never runs an installer, so shipping
	# them would just be dead weight in the .zip.
	Copy-Item -Path "$FilesPath\redist\*.exe"                -Destination "$data"
	Copy-Item -Path "$FilesPath\redist\*.msi"                -Destination "$data"
}
Copy-Item -Path "$SSL_BIN_PATH\libcrypto*"               -Destination "$data"
Copy-Item -Path "$SSL_BIN_PATH\libssl*"                  -Destination "$data"
Copy-Item -Path "install_scripts\*"                      -Destination "$data\scripts\"

# GCC requires some extra libraries. We find out whether this is needed by
# checking which compiler was used to build the .exe. This is embedded into the
# Comments VERSIONINFO field by CMake.
$ver=[System.Diagnostics.FileVersionInfo]::GetVersionInfo("$data_abspath\QVD_Client.exe")
if ($ver.Comments -like 'Built with GNU*') {
	Write-Host "Copying GCC runtime dependencies..."

	foreach ($file in "libgcc_s_seh-1.dll", "libwinpthread-1.dll", "libstdc++-6.dll") {
		Copy-Item -Path "$QT_BIN_PATH\$file" -Destination "$data"
	}
}


$deploy_args = "--verbose=0"
if ( $Verbose ) {
	$deploy_args = "--verbose=2"
}

Write-Host "Deploying Qt..."
windeployqt $deploy_args "$data"
if ( $LastExitCode -gt 0 ) {
	throw "windeployqt failed with status $LastExitCode !"
}

if ($Portable) {
	# windeployqt deja vc_redist.x64.exe (instalador con UAC que nadie ejecuta
	# en un portable): en su lugar, runtime de VC++ app-local junto al .exe.
	Remove-Item "$data\vc_redist.x64.exe" -ErrorAction SilentlyContinue
	$crt = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2019\*\VC\Redist\MSVC\*\x64\Microsoft.VC142.CRT\vcruntime140.dll" |
		Sort-Object FullName | Select-Object -Last 1
	if (!$crt) { throw "No se encuentra el Redist de VC++ 2019 (Microsoft.VC142.CRT)" }
	foreach ($dll in "vcruntime140.dll","vcruntime140_1.dll","msvcp140.dll","msvcp140_1.dll") {
		Copy-Item "$($crt.DirectoryName)\$dll" "$data\"
	}
	& "$PSScriptRoot\check-deps.ps1" -Dir "$data"
	if ($LastExitCode -gt 0) { throw "check-deps: hay DLL importadas que ni van en el paquete ni son de Windows" }
}


if (!$NoSign) {
	Header "Signing"

	$binaries = Get-ChildItem -Path $data -Filter '*.exe' -Recurse -ErrorAction SilentlyContinue -Force
	foreach ($bin in $binaries) {
		$signature = Sign $bin.FullName
	}
}

if ($Portable) {
	# PROTOTYPE (#121): no installer at all. Ship the same self-contained
	# "$data" staging folder that binarycreator would otherwise wrap, plus an
	# empty "Data" subfolder -- its mere presence is what PathTools::
	# appDataRoot() (qtclient/libqvdclient/helpers/pathtools.cpp) checks to
	# switch config/log/pulseaudio storage from %LOCALAPPDATA% to right next
	# to the executable. No admin rights, no registry, no Program Files.
	#
	# Known limitation, not yet solved here: USB pass-through needs the
	# QvdUsbHelper service (LocalSystem), which this build never registers --
	# see #119/#120. It only works portable if that service was already
	# deployed on the host by IT.
	Header "Packaging portable build"

	$junk = New-Item -Path "$data" -Name "Data" -ItemType Directory -Force
	# Placeholder: sin un fichero dentro, "Data" no entra en el .zip,
	# appDataRoot() no lo ve tras descomprimir y el modo portable no se activa.
	$junk = New-Item -Path "$data\Data" -Name ".keep" -ItemType File -Force

	if ("$Env:QVD_DEV_RELEASE") {
		$portable_name = "qvd-client-portable-${git_ver}-${Env:QVD_BUILD}"
	} else {
		$portable_name = "qvd-client-portable-${git_ver}"
	}
	$portable_zip = "$PSScriptRoot\${portable_name}.zip"

	if (Test-Path $portable_zip) {
		Remove-Item $portable_zip -Force
	}
	# Entradas con "/" (Compress-Archive y ZipFile.CreateFromDirectory de
	# PowerShell 5.1 las guardan con "\", fuera del estándar zip)
	Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
	$root = (Resolve-Path $data).Path.TrimEnd('\')
	$za = [IO.Compression.ZipFile]::Open($portable_zip, 'Create')
	Get-ChildItem $root -Recurse -File | ForEach-Object {
		$rel = $_.FullName.Substring($root.Length + 1).Replace('\', '/')
		[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $_.FullName, $rel)
	}
	$za.Dispose()

	$portable_hash = (Get-FileHash $portable_zip).Hash
	$portable_mb = [math]::round( (Get-Item $portable_zip).Length / 1MB, 2 )

	Header "Build completed"
	Write-Host -ForegroundColor blue -NoNewLine "Portable zip: "
	Write-Host "$portable_zip"
	Write-Host -ForegroundColor blue -NoNewLine "Size        : "
	Write-Host "$portable_mb MiB"
	Write-Host -ForegroundColor blue -NoNewLine "SHA256      : "
	Write-Host "$portable_hash"

	exit 0
}


Header "Generating installer config"
ReplaceVariables -InputFile "config\config.xml.in"                        -OutputFile "config\config.xml"
ReplaceVariables -InputFile "packages\com.qindel.qvd\meta\package.xml.in" -OutputFile "packages\com.qindel.qvd\meta\package.xml"

Header "Generating installer"

$creator_args = ""
if ($Verbose) {
	$creator_args = "-v"
}

if ("$Env:QVD_DEV_RELEASE") {
	$installer_name = "qvd-client-installer-${git_ver}-${Env:QVD_BUILD}"
} else {
	$installer_name = "qvd-client-installer-${git_ver}"
}

$installer_file = "$PSScriptRoot\${installer_name}.exe"


Write-Host "Generating installer..."
binarycreator $creator_args -c config\config.xml -p packages "${installer_name}"
if ( $LastExitCode -gt 0 ) {
	throw "binarycreator failed with status $LastExitCode !"
}


if (!$NoSign) {
	$installer_signature = Sign $installer_file
}

$installer_hash = (Get-FileHash $installer_file).Hash
$installer_mb = [math]::round( (Get-Item $installer_file).Length / 1MB, 2 )

# This part can run an uploader script to automatically upload the installer
# wherever appropriate.
#
# The script must be a PowerShell script.
# It takes the path to the generated installer as an argument.
# It returns an array of URLs to where the uploaded installers are.
#
if (! $NoUpload ) {
	$docs = [Environment]::GetFolderPath("MyDocuments")
	$uploader_script = "$docs/installer_uploader.ps1"
	$urls = @( )

	if ( Test-Path "$uploader_script" ) {
		Header "Uploading"

		$urls = &"$uploader_script" "$installer_file"
	} else {
		Write-Host "No uploader script found, looked in $uploader_script"
	}
}

Header "Build completed"
#Write-Host ""
#Write-Host -ForegroundColor white "*********************************************************************************"
#Write-Host -ForegroundColor blue  "                               Build completed"
Write-Host -ForegroundColor blue -NoNewLine "Installer: "
Write-Host "$installer_file"

Write-Host -ForegroundColor blue -NoNewLine "Size     : "
Write-Host "$installer_mb MiB"

Write-Host -ForegroundColor blue -NoNewLine "SHA256   : "
Write-Host "$installer_hash"

Write-Host -ForegroundColor blue -NoNewLine "Signed by: "
Write-Host -NoNewLine $installer_signature.SignerCertificate.Issuer

if ( $installer_signature.SignerCertificate.Issuer -eq $installer_signature.SignerCertificate.Subject ) {
	Write-Host -ForegroundColor red " [SELF-SIGNED]"
} else {
	Write-Host -ForegroundColor green " [Official]"
}

Write-Host -ForegroundColor blue -NoNewLine "Signature: "
Write-Host $installer_signature.Status



Foreach ($url in $urls) {
	Write-Host -ForegroundColor blue -NoNewLine "URL      : "
	Write-Host "$url"
}

Write-Host ""

