# win-sftp-server — encontrado, no perdido (corrección)

Herramienta propia de Qindel, fork de `sftp-server.c` de OpenSSH con
soporte nativo de Windows.

**Corrección sobre el hallazgo anterior:** el repo interno
`qvd-win-sftp-server.git` (servidor legado `super`) está vacío, pero el
código SÍ existe públicamente:

- https://github.com/theqvd/win-sftp-server (org oficial QVD)
- https://github.com/salva/win-sftp-server (fork original de salva)

Ambos apuntan al mismo commit (`4171561`), último cambio real
**2020-12-04 — más de 6 años sin actualizar**. Sincronizado en
`external/win-sftp-server/src/` en este commit.

## Por qué no se puede sustituir sin más por el `sftp-server.exe` oficial de Windows

Windows ya trae su propio `sftp-server.exe` (Win32-OpenSSH, activamente
mantenido por Microsoft, capability `OpenSSH.Server`). Pero este fork tiene
una extensión propia que el oficial no tiene: la opción `-F socketfile`,
que recibe un socket TCP ya establecido serializado en un fichero (vía
`WSADuplicateSocketW`) en vez de hablar el protocolo SFTP por stdin/stdout
como hace el estándar. Es el mecanismo que usa QVD para conectar este
proceso con el canal del backend — no es solo compatibilidad de protocolo,
es integración de transporte. Sustituirlo por el oficial de Microsoft
requeriría cambiar cómo el cliente Windows invoca el proceso, no solo
cambiar el binario.

## Recomendación

Rebase de `win-sftp-server.c` contra una versión actual del
`sftp-server.c` portable de OpenSSH (upstream ha corregido varios CVEs
desde 2020), conservando la extensión `-F`/socket-file por encima. Es un
único fichero C con los cambios de Windows bien aislados — trabajo acotado,
no una reescritura completa. Ver issue de seguimiento.

Licencia original de OpenSSH incluida en `src/OpenSSH-LICENCE`.
