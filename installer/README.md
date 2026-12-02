# Windows installer build scripts
 
## Requirements
 
* PowerShell
 
## Optional
 
### Auto-upload script.
 
Create a script in `My Documents\installer_uploader.ps1`
 
It has to take a filename as an argument, and return a list of URLs where it uploaded it. Pattern:
 
```
$installer_file = $args[0]
$filename = [System.IO.Path]::GetFileName($installer_file)
$urls = @( )

Write-Host "Uploading: $installer_file"

# (Upload the file somewhere)

$urls += "https://myserver.com/qvd-client-qt/$filename"

return $urls
 ```


## Making a self-signed code certificate

If you have no certificate, run `.\makecert.ps1` to make one. If the uploader script exists, the certificate will be uploaded with it. 

## Importing a code certificate

Run `.\importcert.ps1 certificate.crt`

## Building

Run `.\build.ps1`

Accepted arguments:

 * -Verbose: Show more output
 * -NoUpload: Don't run the upload script

## Versions

`build.ps1` takes the version from `git describe`; tags such as `v4.3.0` or `QVD-4.3.0` are accepted.
When building without `build.ps1` set `QVD_VERSION_MAJOR`, `QVD_VERSION_MINOR`, `QVD_VERSION_REVISION` and `QVD_VERSION_FULL`
(otherwise CMake defaults to 5.1.3). The `-Version` passed to `msi/make-msi.ps1`, `msi-app/make-msi.ps1` and
`msi-app/make-msi-usbip.ps1` must match the client version (e.g. `-Version 5.1.3`).
