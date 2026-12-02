#include "sslcerthandler.h"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSslCertificate>

bool isCertificateTrusted(const QSslCertificate &cert) {
    QByteArray hash = cert.digest(QCryptographicHash::Sha256).toHex();
    QSettings settings;
    settings.beginGroup("SSL");
    int size = settings.value("AcceptedCertificates/size", 0).toInt();
    for (int i = 1; i <= size; ++i) {
        QString key = QString("AcceptedCertificates/%1/hash").arg(i);
        QString savedHash = settings.value(key).toString();
        if (savedHash == QString::fromLatin1(hash)) {
            settings.endGroup();
            return true;
        }
    }
    settings.endGroup();
    return false;
}

void saveAcceptedCertificate(const QSslCertificate &cert, QTextStream *err_stream) {
    QByteArray hash = cert.digest(QCryptographicHash::Sha256).toHex();
    QSettings settings;
    settings.beginGroup("SSL");
    int size = settings.value("AcceptedCertificates/size", 0).toInt();
    int newIndex = size + 1;
    QString baseKey = QString("AcceptedCertificates/%1").arg(newIndex);
    settings.setValue(baseKey + "/hash", QString::fromLatin1(hash));
    settings.setValue("AcceptedCertificates/size", newIndex);
    settings.endGroup();
    settings.sync();
    if (err_stream) {
        *err_stream << "Saved server certificate to .ini file under [SSL] AcceptedCertificates." << Qt::endl;
    }
}
