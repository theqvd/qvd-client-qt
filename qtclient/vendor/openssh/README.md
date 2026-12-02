# Vendored OpenSSH sftp-server

The QVD client "shared folders" feature launches an `sftp-server` binary on
the client machine (see
`libqvdclient/slaveclient/commands/slavesharefolderwithvm.cpp`) and serves the
shared directory tree to the VM over the already-established slave channel.

Historically the client relied on the *system* sftp-server shipped by the
OpenSSH packages (`openssh-sftp-server` on Debian/Ubuntu, `openssh-server` on
RHEL). In hardened environments (the typical deployment target of this
client) sshd/sftp-server is frequently disabled, removed or not installable
by policy, silently breaking shared folders. This directory vendors a
standalone `sftp-server` so the feature works without any OpenSSH server
component installed on the system. It is installed as
`/usr/lib/qvd/bin/sftp-server`, which `PathTools::findBin()` already searches
*before* the OpenSSH system paths.

## Provenance

* Source: `openssh-10.4p1.tar.gz` — OpenSSH portable 10.4p1, downloaded from
  https://cdn.openbsd.org/pub/OpenBSD/OpenSSH/portable/
* SHA256: `ef6026dd2aea8d56059638d5d3262902c892ceba9f88395835e0d06d3fb63238`
  (see `SHA256SUM`; verified at build time by `build-sftp-server.sh`).
* GPG: `openssh-10.4p1.tar.gz.asc` verified against the OpenSSH release key
  (`RELEASE_KEY.asc`, Damien Miller <djm@mindrot.org>, fingerprint
  `7168 B983 815A 5EEF 59A4 ADFD 2A3F 414E 7360 60BA`).
* License: BSD (see `LICENCE` inside the tarball) — compatible with
  redistribution alongside this client.

## Why this is safe to vendor

`sftp-server` is deliberately the smallest component of OpenSSH:

* It contains **no network transport, no cryptography and no
  authentication** code. It speaks the SFTP wire protocol over
  stdin/stdout, which the QVD client connects to the (already
  authenticated and TLS-protected) slave channel socket.
* Built with `--without-openssl` it links **only against libc** — no
  OpenSSL, no zlib — so it does not create a parallel copy of crypto
  libraries that would need CVE tracking.
* It runs strictly with the privileges of the desktop user that launched
  the QVD client (no setuid, no privilege separation needed).

The high-profile OpenSSH CVEs of recent years do **not** affect this
component: CVE-2024-6387 "regreSSHion" (sshd signal handler race),
CVE-2023-48795 "Terrapin" (SSH transport protocol), CVE-2023-38408
(ssh-agent PKCS#11), CVE-2025-26465/26466 (ssh client / key exchange DoS)
all live in sshd, the ssh client, ssh-agent or the transport layer — none
of that code is compiled into sftp-server. There is no published CVE
against the sftp-server SFTP protocol handling itself in recent OpenSSH
releases; vendoring the newest upstream release (10.4p1) keeps us at the
current baseline anyway.

Residual risk of vendoring: the binary is no longer updated by the distro's
OpenSSH package. Given the tiny attack surface (a user-privilege process,
reachable only through the QVD slave channel of the user's own session),
bumping the vendored tarball on new client releases is considered
sufficient. Update procedure:

1. Download new `openssh-X.YpZ.tar.gz` + `.asc` from the mirror.
2. `gpg --verify` against `RELEASE_KEY.asc`.
3. Replace tarball + `.asc`, regenerate `SHA256SUM`, bump
   `OPENSSH_VERSION` in `../CMakeLists.txt`.

## Confinement

The vendored binary is additionally confined by MAC policy shipped in
`../security/`: an AppArmor profile (Debian/Ubuntu/SUSE) and an SELinux
module (RHEL/Rocky). See `../security/README.md`.

## Build script

A convenience script is provided to verify and build the bundled OpenSSH
source into a standalone `sftp-server` binary:

- Script: `build-sftp-server.sh` (in this directory)
- Verifies: SHA256 using `SHA256SUM` and GPG signature using `RELEASE_KEY.asc`.
- Configure flags: `--without-openssl --without-zlib --libexecdir=/usr/lib/qvd/bin --prefix=/usr`
- Builds only the `sftp-server` target and copies the resulting binary to
  `./sftp-server` in this vendor directory by default.

Usage examples:

  # make the script executable (one-time)
  chmod +x build-sftp-server.sh

  # build and leave the sftp-server binary in this directory
  ./build-sftp-server.sh

  # build and install to a specific directory
  ./build-sftp-server.sh --install-dir /tmp/qvd-sftp

Requirements: a standard build toolchain (gcc/clang, make), `sha256sum`,
`gpg` and `tar`. The script runs GPG verification in an isolated GNUPG home
so it does not modify the user's keyring.

If you want the script run as part of CI or packaging, add a packaging step
that runs it in a controlled build environment and copies the resulting
`/usr/lib/qvd/bin/sftp-server` into the package payload.
