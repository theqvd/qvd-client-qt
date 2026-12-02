# MAC confinement for the vendored sftp-server

Policy sources confining `/usr/lib/qvd/bin/sftp-server` (see
`../openssh/README.md` for why that binary exists). Two implementations
with the same intent:

* `apparmor/qvd-sftp-server` (+ `apparmor/tunables/qvd-sftp-server`) —
  Debian/Ubuntu/SLES/openSUSE. Installed to `/etc/apparmor.d/` and loaded
  by the deb postinst / rpm %post with `apparmor_parser`.
* `selinux/qvd_sftp_server.te` + `.fc` — RHEL/Rocky/CentOS. Compiled to a
  `.pp` at RPM build time (`selinux-policy-devel`), installed to
  `/usr/share/selinux/packages/` and loaded in %post with `semodule -i`.

## What is enforced

| | allowed | denied |
|---|---|---|
| AppArmor | owner r/w under `@{QVD_SHARE_ROOTS}` (default `@{HOME}`) | `~/.ssh`, `~/.gnupg`, `~/.pki`, keyrings, QVD config (explicit deny) and *everything else* (implicit deny: `/etc`, `/tmp`, other homes, ...) |
| SELinux | manage `user_home_t` content (regular user documents) | `ssh_home_t` (~/.ssh), `gpg_secret_t`, `shadow_t`, `tmp_t`, `etc_t` writes, ... (no allow rule = denied) |

Both were validated on real systems (Ubuntu 24.04 with AppArmor enforce;
Rocky 8.10 with SELinux enforcing) with a harness that reproduces the exact
client launch path — fork() + chdir(share) + dup2(tcp socket->stdin/stdout)
+ execv("sftp-server", "-e") — see `../../../packaging/tests/sftp-confinement/`.

## Design decisions and honest limitations

1. **"Only executable by the QVD client" is not enforceable with
   AppArmor/SELinux as requested in issue #11.** Both MAC systems attach
   policy to the *executed binary*; they cannot restrict *who* executes it
   while the executing parties (the user's shell, the QVD client itself)
   run unconfined. What IS guaranteed: any execution of the vendored
   binary — from the client or from anywhere else — lands in the confined
   profile/domain. Confining the QVD client binary itself would be the
   prerequisite for parent-based restrictions and is out of scope (a GUI
   Qt app profile is large and fragile).

2. **"Only the folder the user shared" cannot be expressed statically.**
   The share folder is chosen at runtime in the GUI; AppArmor profiles and
   SELinux policy are static. Approximation chosen: the user's own files
   (`owner` match / `user_home_t`) minus credential material, everything
   else denied. Admins can narrow AppArmor further via the tunable
   (e.g. `@{QVD_SHARE_ROOTS}=@{HOME}/QVD-Share`).
   The *exact* per-share restriction is achievable with **Landlock**
   (kernel >= 5.13, no root needed): the client would install a Landlock
   ruleset scoped to `m_folder` between fork() and execv() in
   `slavesharefolderwithvm.cpp`. Recommended follow-up; complementary to
   (not a replacement for) these profiles on older kernels.

3. `sftp-server` follows absolute paths and `..` sent by the VM side —
   cwd is the share folder but nothing in the protocol limits it to that
   subtree (no chroot). That is exactly why this confinement matters: the
   baseline test (no profile) reads `~/.ssh/*` and `/etc/passwd`-class
   files happily.

4. SELinux denials of home content are covered by base-policy
   `dontaudit` rules on RHEL 8: a blocked read of `~/.ssh` returns
   EACCES but logs no AVC unless `semodule -DB` (audit-all) is active.
   Keep that in mind when debugging "shared folders shows nothing".
