#include <QtTest>
#include <QByteArray>
#include <QDebug>

#include "helpers/logmask.h"

class tst_LogMask : public QObject
{
    Q_OBJECT

private slots:
    void slaveKeyHeader();
    void slaveKeyOtherCase();
    void slaveKeyInQDebugDump();
    void authorization();
    void authSso();
    void nxCookieHeader();
    void passwordAndToken();
    void plainTextUntouched();
};

static const QString KEY = "Y5BIaPk7jPw9vgK7KaqyK2aJYPlerpHCTh7oDeHpTXsSgsjS2H6vr";

void tst_LogMask::slaveKeyHeader()
{
    const QString out = maskSecrets("Received HTTP header: X-QVD-Slave-Key: " + KEY + "\r\n");
    QVERIFY(!out.contains(KEY));
    QVERIFY(out.contains("X-QVD-Slave-Key: ********"));
}

void tst_LogMask::slaveKeyOtherCase()
{
    QVERIFY(!maskSecrets("x-qvd-slave-key:" + KEY).contains(KEY));
    QVERIFY(!maskSecrets("X-Qvd-Slave-Key :   " + KEY).contains(KEY));
}

void tst_LogMask::slaveKeyInQDebugDump()
{
    // The leak seen in the field: the whole 101 response written by QDebug
    // from QVDNetworkReply when data arrives while the reply is idle.
    QByteArray data = "HTTP/1.1 101 Switching Protocols\r\nX-QVD-Slave-Key: " + KEY.toUtf8() + "\r\nUpgrade: qvd\r\n\r\n";
    QString line;
    QDebug(&line) << "Received data " << data << " from socket when not expecting any!";
    QVERIFY(line.contains(KEY));  // sanity: the raw dump does contain the key
    const QString out = maskSecrets(line);
    QVERIFY(!out.contains(KEY));
    QVERIFY(out.contains("Upgrade: qvd"));
    QVERIFY(out.contains("from socket when not expecting any!"));
}

void tst_LogMask::authorization()
{
    QVERIFY(!maskSecrets("REQUEST: GET /x\nAuthorization: Basic dXNlcjpwdw==\n").contains("dXNlcjpwdw"));
    QVERIFY(!maskSecrets("Authorization: Bearer abc.def.ghi").contains("abc.def"));
}

void tst_LogMask::authSso()
{
    QVERIFY(!maskSecrets("Auth-4142: c2VjcmV0\r\n").contains("c2VjcmV0"));
}

void tst_LogMask::nxCookieHeader()
{
    // Cookie de nxagent (qvd#6182): da acceso al display de la sesión.
    const QString cookie = "0123456789abcdef0123456789abcdef";
    const QString out = maskSecrets("Received HTTP header: X-QVD-NX-Cookie: " + cookie + "\r\n");
    QVERIFY(!out.contains(cookie));
    QVERIFY(out.contains("X-QVD-NX-Cookie: ********"));
}

void tst_LogMask::passwordAndToken()
{
    QVERIFY(!maskSecrets("GET /qvd/ping?token=abcdef123&x=1").contains("abcdef123"));
    QVERIFY(maskSecrets("GET /qvd/ping?token=abcdef123&x=1").contains("&x=1"));
    QVERIFY(!maskSecrets("password = hunter2").contains("hunter2"));
    QVERIFY(!maskSecrets("\"password\" = QVariant(QString, \"hunter2\")").contains("hunter2"));
}

void tst_LogMask::plainTextUntouched()
{
    const QString msg = "Connecting with parameters host=example.org port=8443";
    QCOMPARE(maskSecrets(msg), msg);
}

QTEST_MAIN(tst_LogMask)

#include "tst_logmask.moc"
