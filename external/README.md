# Dependencias de terceros vendorizadas del cliente Windows

`installer/build.ps1` copia binarios de aquí (`external/<dep>/`) al staging del
paquete Windows. Hasta 2026-08-28 esos binarios se recuperaban a mano de un
instalador legado público de 2021 (`qvd-client-installer-4.2.0.exe`), sin
versión ni procedencia rastreada — ver auditoría en
la issue interna qvd-pkg#30.

Cada subcarpeta fija la versión/commit upstream exacto. Ninguna vendoriza el
código fuente completo (igual que ya hace
el repositorio de empaquetado qvd-nx-debian para Linux
con la misma dependencia nx-libs): se referencia el commit/tag pinneado y se
compila en el paso de empaquetado, no se guardan los binarios en git.

| Dependencia | Estado |
|---|---|
| `nx/` (nxproxy) | Pin confirmado |
| `vcxsrv/` | Pin confirmado |
| `pulseaudio/` | Procedencia identificada (PulseAudio v14.2 + 4 parches de pgaskin/pulseaudio-win32) — ver `pulseaudio/VERSION` |
| `win-sftp-server/` | Código localizado en GitHub (theqvd/win-sftp-server, fork de salva) e incluido en `src/win-sftp-server.c` — ver `win-sftp-server/README.md` |
