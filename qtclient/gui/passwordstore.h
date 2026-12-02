#ifndef PASSWORDSTORE_H
#define PASSWORDSTORE_H

#include <QByteArray>
#include <QString>

// Contraseña de "Recordar contraseña" en la configuración del usuario.
// En Windows se cifra con DPAPI del usuario (CryptProtectData) y se guarda
// como "dpapi:<base64>"; en macOS va al llavero del usuario (Security.framework) y en el fichero
// de configuracion solo queda la marca "keychain:v1"; en el resto de plataformas sigue en Base64.
// unprotect() acepta también el formato antiguo (Base64 sin prefijo) y
// marca *legacy para que el llamante lo reescriba protegido.
namespace PasswordStore {
QByteArray protect(const QString &password);
QString unprotect(const QByteArray &stored, bool *legacy = nullptr);
// Borra la contraseña recordada del almacen externo (llavero de macOS); no hace nada en el resto.
void forget();
}

#endif // PASSWORDSTORE_H
