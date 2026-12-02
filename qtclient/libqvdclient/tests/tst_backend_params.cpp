#include <QtTest>

#include "backends/qvdnxbackend.h"
#include "backends/qvdxfreerdpbackend.h"
#include "qvdconnectionparameters.h"

// Each backend keeps its own copy of the connection parameters. The GUI creates one backend per
// session and QVDClient hands every one the same parameters object through QVDBackend*: when the
// backends kept that pointer and deleted it, quitting after a second session crashed (double delete).
class tst_BackendParams : public QObject
{
    Q_OBJECT

private slots:
    void ownCopy();
    void twoSessionsSameParameters();
};

void tst_BackendParams::ownCopy()
{
    QVDConnectionParameters shared;
    shared.setHost("qvd.example");
    QVDNXBackend backend;
    QVDBackend *base = &backend;
    base->setParameters(&shared);
    QVERIFY(base->parameters() != nullptr);
    QVERIFY(base->parameters() != &shared);
    QCOMPARE(base->parameters()->host(), QString("qvd.example"));
    QCOMPARE(base->parameters()->parent(), static_cast<QObject *>(&backend));

    shared.setHost("other.example");
    base->setParameters(&shared);
    QCOMPARE(base->parameters()->host(), QString("other.example"));
}

void tst_BackendParams::twoSessionsSameParameters()
{
    QVDConnectionParameters *shared = new QVDConnectionParameters();
    shared->setHost("qvd.example");
    QObject *window = new QObject();
    QList<QVDBackend *> backends{new QVDNXBackend(window), new QVDNXBackend(window), new QVDXfreerdpBackend(window)};
    for (QVDBackend *b : backends)
        b->setParameters(shared);   // as QVDClient::qvd_vmConnected() does
    delete window;                  // as ~MainWindow() at the end of main()
    QCOMPARE(shared->host(), QString("qvd.example"));
    delete shared;
}

QTEST_MAIN(tst_BackendParams)
#include "tst_backend_params.moc"
