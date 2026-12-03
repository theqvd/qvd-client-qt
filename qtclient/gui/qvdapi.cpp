#include <QDebug>
#include <functional>
#include <cstring>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QSslCertificate>
#include <QSslError>
#include <QTextStream>
#include <QVariantMap>
#ifdef Q_OS_UNIX
#include <QSocketNotifier>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

#include "qvdconnectionparameters.h"

// Project headers
#include "backends/qvdnxbackend.h"
#include "backends/qvdxfreerdpbackend.h"
#include "qvdapi.h"
#include "qvdclient.h"
#include "sslcerthandler.h"

namespace QVDAPI {
void handleSslErrors(QVDClient *client, QEventLoop *loop, QTextStream &err_stream,
                     const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
    bool autoAccept = client->parameters() && (client->parameters()->sslNoCertCheck() || client->parameters()->sslSaveCert());
    bool saveCert = client->parameters() && client->parameters()->sslSaveCert();
    if (autoAccept) {
        err_stream << "SSL errors occurred, auto-accepting due to --ssl-no-cert-check or --ssl-save-cert:" << Qt::endl;
        for (const auto &err : errors) {
            err_stream << "  " << err.errorString() << Qt::endl;
        }
        if (saveCert && !peerCerts.isEmpty()) {
            saveAcceptedCertificate(peerCerts.first(), &err_stream);
        }
        continue_connection = true;
    } else {
        bool trusted = false;
        if (!peerCerts.isEmpty()) {
            trusted = isCertificateTrusted(peerCerts.first());
        }
        if (trusted) {
            qInfo() << "SSL certificate is trusted (previously accepted). Continuing connection.";
            continue_connection = true;
        } else {
            err_stream << "SSL certificate verification failed:" << Qt::endl;
            for (const auto &err : errors) {
                err_stream << "  " << err.errorString() << Qt::endl;
            }
            err_stream << "Connection aborted due to SSL errors. To ignore SSL errors, use --ssl-no-cert-check or --ssl-save-cert." << Qt::endl;
            continue_connection = false;
            QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
        }
    }
}
}  // namespace QVDAPI

int runPing(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    int exitCode = 0;
    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });
    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [&](QAbstractSocket::SocketError err) {
        qDebug() << "[runPing] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client]() {
        qDebug() << "[runPing] connectionEstablished, client pointer:" << client;
        client->ping();
    });

    bool pingSuccess = false;
    QString pingReply;
    int pingStatusCode = -1;
    QObject::connect(client, &QVDClient::pingReplyReceived, loop, [&](const QString &reply) {
        qDebug() << "[runPing] pingReplyReceived, reply:" << reply;
        pingReply = reply.trimmed();
        pingSuccess = !pingReply.isEmpty();
        QVDNetworkReply *lastReply = client->findChild<QVDNetworkReply *>();

        if (lastReply) {
            pingStatusCode = lastReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        }
        loop->quit();
    });

    client->connectToQVD();
    loop->exec();
    if (exitCode == 3) {
        delete client;
        delete loop;
        return exitCode;
    }
    if (exitCode == 0 && pingSuccess) {
        out_stream << pingReply << Qt::endl;
    } else if (exitCode == 0) {
        err_stream << "Ping failed.";
        if (pingStatusCode != -1) {
            err_stream << " HTTP status code: " << pingStatusCode;
        }
        err_stream << Qt::endl;
        exitCode = 1;
    }
    delete client;
    delete loop;
    return exitCode;
}

int runListVMs(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    QVDConnectionParameters *inlineParams = client->parameters();
    int exitCode = 0;

    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });

    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [&](QAbstractSocket::SocketError err) {
        qDebug() << "[runListVMs] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client]() {
        client->requestVMList();
    });
    QObject::connect(client, &QVDClient::vmListReceived, loop, [&](const QList<QVDClient::VMInfo> &vm_list) {
        QJsonArray arr;
        for (const auto &vm : vm_list) {
            QJsonObject obj;
            obj["name"] = vm.name;
            obj["id"] = vm.id;
            obj["blocked"] = vm.blocked;
            obj["protocol"] = vm.protocol;
            obj["state"] =
                (vm.state == QVDClient::Running) ? "running" : (vm.state == QVDClient::Starting) ? "starting"
                                                                                                 : "stopped";
            obj["is_application"] = 0;
            arr.append(obj);
        }
        QJsonDocument doc(arr);
        out_stream << doc.toJson(QJsonDocument::Compact) << Qt::endl;
        loop->quit();
    });
    client->connectToQVD();
    loop->exec();
    if (exitCode == 3) {
        delete client;
        delete loop;
        return exitCode;
    }
    delete client;
    delete loop;
    return exitCode;
}

#ifdef Q_OS_UNIX
// SIGTERM/SIGINT/SIGHUP in --connect-to-vm: without this the process dies on the spot and the
// X server, window manager and nxproxy it started are left running (orphaned). The handler only
// writes to a pipe (async-signal-safe); the cleanup runs on the main thread via QSocketNotifier.
// SA_RESETHAND: a second signal kills the client the usual way if the cleanup hangs.
static int g_cli_term_pipe[2] = {-1, -1};

static void cliTermHandler(int sig) {
    const char c = static_cast<char>(sig);
    ssize_t r = write(g_cli_term_pipe[1], &c, 1);
    (void)r;
}

static QSocketNotifier *installCliTermHandler(const std::function<void(int)> &onSignal) {
    if (pipe(g_cli_term_pipe) != 0)
        return nullptr;
    fcntl(g_cli_term_pipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(g_cli_term_pipe[1], F_SETFD, FD_CLOEXEC);
    auto *notifier = new QSocketNotifier(g_cli_term_pipe[0], QSocketNotifier::Read);
    QObject::connect(notifier, &QSocketNotifier::activated, notifier, [onSignal, notifier]() {
        char c = 0;
        if (read(g_cli_term_pipe[0], &c, 1) == 1) {
            notifier->setEnabled(false);
            onSignal(static_cast<int>(c));
        }
    });
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = cliTermHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
    return notifier;
}

static void removeCliTermHandler(QSocketNotifier *notifier) {
    signal(SIGTERM, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    delete notifier;
    for (int &fd : g_cli_term_pipe) {
        if (fd >= 0)
            close(fd);
        fd = -1;
    }
}
#endif

int runConnectToVM(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    QVDConnectionParameters *inlineParams = client->parameters();
    int exitCode = 0;

    QVDBackend *backend = nullptr;
    if (params)
        qDebug() << "runConnectToVM called with params:" << *params;  // operator<< oculta credenciales
    else
        qDebug() << "runConnectToVM called with params: (null)";

    QString protocol = params ? params->vmProtocol().toLower() : QStringLiteral("nx");
    if (protocol == "rdp") {
        backend = new QVDXfreerdpBackend(client);
    } else {
        backend = new QVDNXBackend(client);
    }
    backend->setParameters(params);
    client->setBackend(backend);

    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });

    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [client, loop, &err_stream, &exitCode, backend](QAbstractSocket::SocketError err) {
        qDebug() << "[runConnectToVM] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        // A raw socket error (e.g. the L7R closing the control connection)
        // is not routed through QVDClient::disconnectFromQVD() anywhere
        // else, unlike HTTP-level errors (checkReply) or backend failures
        // (backend_failed()). Without this, active QVDSlaveClient instances
        // (USB/folder shares) are never told to stop(): they are plain
        // QObjects with no parent, so the `delete client` below does not
        // cascade-delete them either, and a shared USB device is left
        // bound to usbip-host on the client until a manual rebind.
        //
        // backend->stop() must run before the backend is destroyed, in any
        // order. QVDNXBackend::stop() explicitly deletes m_forwarder
        // (SocketForwarder) while its referenced sockets are still alive.
        // Without that, ~QVDNXBackend() deletes m_forwarder implicitly via
        // Qt's deleteChildren() (part of the QObject base dtor, which runs
        // dead last), by which point m_proxy_listener -- a plain C++ member
        // destroyed earlier, in normal member-destruction order -- and the
        // QTcpSocket it owned are already gone: SocketForwarder holds a
        // C++ reference (not pointer) to that socket, so its destructor
        // dereferences a dangling reference and crashes. This normally
        // never triggers because processFinished() (nxproxy exiting) calls
        // stop() first; but a raw socket error on the control connection
        // has no such implicit call, so deleting the backend directly here
        // hits it every time.
        backend->stop();
        backend->deleteLater();
        client->disconnectFromQVD();
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
        qDebug() << "[runConnectToVM] Quitting event loop after socket error";
        return;
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client, params]() {
        client->connectToVM(params->vmId());
    });
    QObject::connect(client, &QVDClient::vmConnected, client, [&](int) {
        out_stream << "VM connection established." << Qt::endl;
        // Do not quit loop here; wait for backend process to exit
    });
    // Wait for backend process to finish before quitting the loop
    QObject::connect(backend, &QVDBackend::processExited, loop, &QEventLoop::quit);
#ifdef Q_OS_UNIX
    // Same cleanup as the socketError path: stop the backend (nxproxy, X server), disconnect, quit.
    int term_signal = 0;
    QSocketNotifier *term_notifier = installCliTermHandler([client, loop, backend, &term_signal](int sig) {
        qInfo() << "[runConnectToVM] signal" << sig << "received, closing the session";
        term_signal = sig;
        backend->stop();
        client->disconnectFromQVD();
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
#endif
    client->connectToQVD();
    loop->exec();
#ifdef Q_OS_UNIX
    removeCliTermHandler(term_notifier);
    // Stopping the backend reports its own errors (X server killed...): the signal decides the exit code.
    if (term_signal)
        exitCode = 128 + term_signal;
#endif
    qDebug() << "[runConnectToVM] loop->exec() returned, exitCode:" << exitCode;
    if (exitCode == 3) {
        delete client;
        delete loop;
        qDebug() << "[runConnectToVM] returning after SSL error, exitCode:" << exitCode;
        return exitCode;
    }
    delete client;
    delete loop;
    qDebug() << "[runConnectToVM] returning, exitCode:" << exitCode;
    return exitCode;
}

int runStopVm(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    int exitCode = 0;

    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });
    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [&](QAbstractSocket::SocketError err) {
        qDebug() << "[runStopVm] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client, params]() {
        client->stopVM(params->vmId());
    });
    QObject::connect(client, &QVDClient::vmPoweredDown, client, [&](int) {
        out_stream << "VM stopped successfully." << Qt::endl;
        loop->quit();
    });
    client->connectToQVD();
    loop->exec();
    if (exitCode == 3) {
        delete client;
        delete loop;
        return exitCode;
    }
    delete client;
    delete loop;
    return exitCode;
}

int runAuthenticateUser(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    int exitCode = 0;

    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });
    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [&](QAbstractSocket::SocketError err) {
        qDebug() << "[runAuthenticateUser] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client]() {
        client->authenticateUser();
    });
    QObject::connect(client, &QVDClient::userAuthInfoReceived,
                     loop, [&](const QVDClient::UserAuthInfo &info) {
                         QJsonObject obj;
                         obj["login"] = info.login;
                         QJsonDocument doc(obj);
                         out_stream << doc.toJson(QJsonDocument::Compact) << Qt::endl;
                         loop->quit();
                     });
    QObject::connect(client, &QVDClient::finished, loop, [client, &out_stream, &err_stream, loop, &exitCode]() {
        // Find the last QVDNetworkReply
        QVDNetworkReply *reply = client->findChild<QVDNetworkReply *>();
        int httpCode = -1;
        if (reply) {
            httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        }
        if (httpCode != 200) {
            err_stream << "Authentication failed. HTTP code: " << httpCode << Qt::endl;
            exitCode = 1;
            loop->quit();
        }
    });
    client->connectToQVD();
    loop->exec();
    if (exitCode == 3) {
        delete client;
        delete loop;
        return exitCode;
    }
    delete client;
    delete loop;
    return exitCode;
}

int runListApplications(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    int exitCode = 0;

    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });
    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [&](QAbstractSocket::SocketError err) {
        qDebug() << "[runListApplications] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client]() {
        client->listApplications();
    });

    QObject::connect(client, &QVDClient::vmListReceived, loop, [&](const QList<QVDClient::VMInfo> &vm_list) {
        // Output as JSON array
        QJsonArray arr;
        for (const auto &vm : vm_list) {
            QJsonObject obj;
            obj["name"] = vm.name;
            obj["id"] = vm.id;
            obj["blocked"] = vm.blocked;
            obj["state"] = vm.state;
            obj["protocol"] = vm.protocol;
            arr.append(obj);
        }
        out_stream << QJsonDocument(arr).toJson(QJsonDocument::Compact) << Qt::endl;
        loop->quit();
    });
    client->connectToQVD();
    loop->exec();
    if (exitCode == 3) {
        delete client;
        delete loop;
        return exitCode;
    }
    delete client;
    delete loop;
    return exitCode;
}

int runCreateAuthToken(QVDConnectionParameters *params) {
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    QVDClient *client = new QVDClient(nullptr);
    client->setParameters(params);
    QEventLoop *loop = new QEventLoop;
    int exitCode = 0;

    QObject::connect(client, &QVDClient::sslErrors, client,
                     [client, loop, &err_stream, &exitCode](const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection) {
                         QVDAPI::handleSslErrors(client, loop, err_stream, errors, peerCerts, continue_connection);
                         if (!continue_connection) {
                             exitCode = 3;
                             QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
                         }
                     });
    QObject::connect(client, &QVDClient::connectionError, loop, [&](QVDClient::ConnectionError err, QString msg) {
        err_stream << "Error: " << msg << Qt::endl;
        exitCode = 1;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });
    QObject::connect(client, &QVDClient::socketError, loop, [&](QAbstractSocket::SocketError err) {
        qDebug() << "[runCreateAuthToken] socketError handler called, error:" << client->getSocket()->errorString();
        err_stream << "Socket error: " << client->getSocket()->errorString() << Qt::endl;
        exitCode = 2;
        QMetaObject::invokeMethod(loop, "quit", Qt::QueuedConnection);
    });

    QObject::connect(client, &QVDClient::connectionEstablished, client, [client]() {
        client->createAuthToken();
    });

    QObject::connect(client, &QVDClient::authTokenReceived,
                     loop, [&](const QVDClient::AuthToken &token) {
                         QJsonObject obj;
                         obj["auth_token"] = token.auth_token;
                         obj["auth_params_id"] = token.auth_params_id;
                         QJsonDocument doc(obj);
                         out_stream << doc.toJson(QJsonDocument::Compact) << Qt::endl;
                         loop->quit();
                     });
    // Ensure loop quits and error is printed on failure (e.g., HTTP 401)
    QObject::connect(client, &QVDClient::finished, loop, [client, &err_stream, loop, &exitCode]() {
        QVDNetworkReply *reply = client->findChild<QVDNetworkReply *>();
        int httpCode = -1;
        if (reply) {
            httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        }
        if (httpCode != 200) {
            err_stream << "Authentication token request failed. HTTP code: " << httpCode << Qt::endl;
            exitCode = 1;
            loop->quit();
        }
    });
    client->connectToQVD();
    loop->exec();
    if (exitCode == 3) {
        delete client;
        delete loop;
        return exitCode;
    }
    delete client;
    delete loop;
    return exitCode;
}
