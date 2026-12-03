# Changelog
All notable changes to this project will be documented in this file.

The format is based on Keep a Changelog (https://keepachangelog.com/en/1.0.0/) and this project loosely adheres to Semantic Versioning.

## [Unreleased]
### Added
- (placeholder) Add new items here.

## [5.2.1] - 2026-12-03
### Added
- Linux: the .deb and .rpm packages recommend `qvd-pulseaudio` (compressed audio needs it).
- Linux: the .rpm owns `/usr/lib/qvd` and `/usr/share/QVD_Client`, so `dnf remove` leaves nothing behind.
- README: install section for Ubuntu and Rocky Linux (EPEL and CRB are needed on Rocky).

### Fixed
- macOS: the client starts its own PulseAudio whenever audio is enabled, with or without compression (before, without compression nothing listened on the audio port and there was no sound).
- CLI: boolean options accept `true`/`false` (`--audio-compression false`) and still work as plain flags.
- macOS: the temporary PulseAudio `.pa` file is removed when the client exits.
- macOS: the lines of the client's PulseAudio are logged with their own level (error, warning, info, debug); no more false `CRIT Failed to find default.pa` entries.
- Portable mode: the log goes to `Data/logs` next to the executable even though it is opened before the application object exists (it went to the user's local data folder).
- The second factor is no longer stored in the preferences (#142); a value saved by an older version is deleted and never used, also when connecting from the command line.

## [5.2.0] - 2026-12-02
### Added
- macOS USB redirection (#141): `qvd-usbipd` system service inside the app (LaunchDaemon registered with `SMAppService`, approved once by the user in System Settings > General > Login Items, or by MDM), based on usbipdcpp and libusb. It exports only the device the client asks for and hands the client, over XPC, a descriptor already attached to a USB/IP session of that device: no listening port. Both ends check each other's code signature. USB tab, device list and hotplug on macOS 13.3 or later; `--register-usb-service` / `--unregister-usb-service` (the Homebrew cask unregisters before removing the app). Built only with `QVD_ENABLE_USB_MACOS=1` (`installer/macos-portable`).
- libusb, fmt, spdlog and asio in `deps.lock` / `build-deps.sh` (only used by the USB service).
- macOS: compressed audio (Opus) and microphone. The bundled PulseAudio 17 carries the QVD Opus patch (`patches/pulseaudio-17.0-qvd-opus.diff`).

### Changed
- The macOS USB service is named `com.theqvd.client.usb`. The user approves it once; it is not repaired automatically any more (that removed the approval).
- NX performance: `TCP_NODELAY` on the sockets to the server and to nxproxy, App Nap disabled during a session on macOS, connection type WAN by default (was ADSL).
- Return in the user, password or second factor field connects.

### Fixed
- macOS: the client no longer hangs when the session ends with shared folders (SIGCHLD handler chained) and no longer crashes on quit.
- The client's own PulseAudio is stopped when the client exits, also with `--connect-to-vm`, on macOS and Linux.
- SIGTERM, SIGINT and SIGHUP close the session cleanly, in the GUI and with `--connect-to-vm` (they left the client's PulseAudio orphaned).
- Linux: the TCP module the client loads in the system's PulseAudio is unloaded when the session ends.
- Translations: the new 5.2.0 strings are translated in all the languages.
- Linux: compressed audio did not play (also in 5.1.3): the local PulseAudio now starts before nxproxy.
- Audio inside the VM also needs the matching VMA fix on the server side: PulseAudio run as the session user and no microphone echo.

## [5.1.3] - 2026-12-01
### Added
- Portable macOS client (#138): own X server inside the .app, nxproxy bundled, password in the Keychain, signing and notarization scripts.
- Windows: nxproxy found in `<app>\bin`, VcXsrv closed with each session, `concrt140.dll` shipped with VcXsrv, firewall rules in the MSI.
- Windows: release recipe for the USB variant (`release-usbip.ps1`: portable with `qvdusbhelper.exe`, app MSI with firewall rules, QvdUsbHelper MSI) next to the no-USB one; 64-bit nxproxy (nxcomp 3.5.99.26) shipped without debug symbols; `repack-signed.ps1` to rebuild the packages with signed binaries.
- Generic credential provider extension point (`CredentialProvider` + registry) and CMake option `QVD_EXTENSION_DIR` (empty by default) to build an extension into libqvdclient. `QVD_VERSION_SUFFIX` optionally appends a suffix to the version.

### Changed
- Linux packaging (.deb): FreeRDP 3 preferred (`freerdp3-x11 | freerdp2-x11`); the package installs `/usr/lib/qvd/bin/xfreerdp -> /usr/bin/xfreerdp3` so the client finds the FreeRDP 3 binary (Debian/Ubuntu only ship `xfreerdp3`) and falls back to `/usr/bin/xfreerdp` of FreeRDP 2 when the link is dangling.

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
