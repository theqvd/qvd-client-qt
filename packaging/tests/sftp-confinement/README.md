# sftp-server confinement validation

`sftp_harness.py` reproduces the exact way the QVD client launches the
vendored sftp-server (`slavesharefolderwithvm.cpp`): real TCP socket,
`fork()`, `chdir(share)`, `dup2(sock -> stdin/stdout)`, `execv(binary, -e)`,
then speaks raw SFTP v3 over the socket like the VM's slave server would.

Typical validation session (as a regular user, on a host with the package
installed and the MAC policy loaded):

    H="./sftp_harness.py --share $HOME/qvd-share-test"

    # must succeed (feature keeps working under confinement)
    $H read  doc.txt
    $H write nuevo.txt "hola"
    $H ls    .

    # must fail with PERMISSION_DENIED (exit code 3)
    $H read  $HOME/.ssh/id_something
    $H read  /etc/shadow
    $H write /tmp/evil.txt x

Evidence of MAC (not DAC) enforcement:

* AppArmor (Ubuntu/SUSE):
  `journalctl -k | grep 'apparmor="DENIED".*qvd-sftp-server'`
* SELinux (RHEL/Rocky): denials are dontaudit'ed by base policy; run
  `semodule -DB` first, repeat the denied case, then
  `ausearch -m AVC | grep qvd_sftp_t` and restore with `semodule -B`.

Validated for real on 2026-08-05: Ubuntu 24.04 (AppArmor enforce) and
Rocky 8.10 (SELinux enforcing), both from the packaged binary paths.
