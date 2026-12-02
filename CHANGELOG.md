# Changelog
All notable changes to this project will be documented in this file.

The format is based on Keep a Changelog (https://keepachangelog.com/en/1.0.0/) and this project loosely adheres to Semantic Versioning.

## [Unreleased]
### Added
- (placeholder) Add new items here.

## [5.1.3] - YYYY-MM-DD (fecha al crear la etiqueta QVD-5.1.3)
### Added
- Portable macOS client (#138): own X server inside the .app, nxproxy bundled, password in the Keychain, signing and notarization scripts.
- Windows: nxproxy found in `<app>\bin`, VcXsrv closed with each session, `concrt140.dll` shipped with VcXsrv, firewall rules in the MSI.
- Windows: release recipe for the USB variant (`release-usbip.ps1`: portable with `qvdusbhelper.exe`, app MSI with firewall rules, QvdUsbHelper MSI) next to the no-USB one; 64-bit nxproxy (nxcomp 3.5.99.26) shipped without debug symbols; `repack-signed.ps1` to rebuild the packages with signed binaries.
- Generic credential provider extension point (`CredentialProvider` + registry) and CMake option `QVD_EXTENSION_DIR` (empty by default) to build an extension into libqvdclient. `QVD_VERSION_SUFFIX` optionally appends a suffix to the version.

### Removed
- The customer-specific single sign-on code and its build toggle. They now live outside the core, in the repository of the customer's deployment.

### Security
- nxproxy uses the nxagent cookie sent by the server (qvd#6182) instead of an open display (not yet on Windows).
- Local X server with authorization instead of `-ac` (VcXsrv on Windows, own X server on macOS); nxproxy listens on loopback only.
- Remembered password encrypted with DPAPI on Windows and stored in the Keychain on macOS (migrated from Base64).
- Secrets (credentials, token, slave channel key, nxagent cookie, SSO headers) masked in the central log handler (`tst_logmask`).

## [5.1.0] - 2025-09-10
### Added
- Initial public Qt client packaging structure (RPM & DEB) with automated build metadata (timestamp + git hash) for traceable snapshot builds.
- RPM release suffix and Debian revision generation (timestamp + optional short commit) for distinguishing builds.
- USB/IP functionality with root privilege operations via a dedicated setuid helper (`qvdusbiphelper`).
- Command line interface and `qvdclient://` URI handling (connection invocation from links / scripts).
- Parameter `--shared-usb-bus-id` and persistence for shared USB devices in settings.
- Extensive i18n: added de_DE, fr_FR, it_IT, pt_PT, zh_CN, zh_TW, ru_RU, ja_JP plus updates to en_US, es_ES, es_MX; resolved translation warnings.
- Connection profile handling for xfreerdp (Windows desktop integration) and Windows translation set.
- Multi-distro Jenkins matrix build (Ubuntu 22.04 / 24.04, Rocky 9, SLES 15 SP4) and nx-libs optional builds.
- Core test targets: linebuffer, keyboard detector, USB/IP, path tools, pulseaudio.

### Changed
- Refactoring and cleanup of dates and i18n resources.
- Centralized versioning through CMake; distribution build scripts inject dynamic metadata (no semantic version pollution).
- Documentation updates (help text, USB/IP flow description, test guide).

### Fixed
- Remember/save password option persistence issues (checkbox logic corrected).
- Sharing more than one folder (multi-folder share bug resolved).
- Persistence problems for shared USB devices and parameter handling.
- sftp-server defunct process cleanup.
- Proper CLI exit status on SSL / other errors (non-zero on failure).
- Translation warnings and missing/incorrect US English translation entries.

### Security
- Signed RPM artifacts with project GPG key.
- Introduced least-privilege approach by isolating privileged USB/IP operations in a small auditable helper binary.

[5.1.0]: https://example.com/qvd-client-qt/releases/v5.1.0
