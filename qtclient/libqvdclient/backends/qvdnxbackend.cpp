#include "qvdnxbackend.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryFile>
#include <QProcess>
#include <QRegularExpression>
#include <QtGlobal>
#include <random>

#include "helpers/pathtools.h"
#include "helpers/portallocator.h"

QVDNXBackend::QVDNXBackend(QObject *parent) : QVDBackend(parent) {
    QObject::connect(&m_proxy_listener, &QTcpServer::newConnection, this, &QVDNXBackend::connectionAccepted);
    QObject::connect(&m_process, SIGNAL(started()), this, SLOT(processStarted()));
    QObject::connect(&m_process, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(processFinished(int, QProcess::ExitStatus)));
    QObject::connect(&m_process, SIGNAL(readyReadStandardError()), this, SLOT(processStderrReady()));
    QObject::connect(&m_process, SIGNAL(readyReadStandardOutput()), this, SLOT(processStdoutReady()));

    QObject::connect(&m_x_server_launcher, SIGNAL(running()), this, SLOT(XServerReady()));
    QObject::connect(&m_x_server_launcher, &XServerLauncher::failed, this, &QVDNXBackend::XServerFailed);
    QObject::connect(&m_x_server_launcher, &XServerLauncher::closedByUser, this, &QVDNXBackend::XServerClosedByUser);
    setNxproxyBinary(PathTools::findBin("nxproxy"));

    setSlavePort(PortAllocator::findAvailablePort());
}

QVDNXBackend::~QVDNXBackend() {
    // Disconnect m_process's signals before it is implicitly destroyed below.
    // QProcess's destructor kills/waits for a still-running (or just-crashed
    // but not yet reaped) process, and that internal teardown can flush a
    // pending finished()/errorOccurred() signal synchronously. Left
    // connected, that reenters processFinished()/processError() on `this`
    // while we are already inside ~QVDNXBackend() -- a half-destroyed object
    // (m_forwarder may already be gone) -- and crashes. Reproduced live:
    // nxproxy crashing at the same time the backend is deleteLater()'d for
    // an unrelated reason (the QVD control connection dropping) hits this
    // reentrancy.
    m_process.disconnect();

    // El forwarder es hijo de this y Qt lo borraria al final (deleteChildren), despues de
    // destruir m_proxy_listener y el socket de nxproxy que referencia: ese socket, al morir,
    // le entregaba readChannelFinished() con el forwarder vivo y la otra referencia ya colgando
    // (SIGSEGV en SocketForwarder::socketA_finished al salir con la sesion abierta). Se borra
    // aqui, con los dos sockets aun vivos, igual que hace stop().
    delete m_forwarder;
    m_forwarder = nullptr;
}

QVDConnectionParameters *QVDNXBackend::getParameters() const {
    return m_parameters;
}

QString QVDNXBackend::nxproxyBinary() const {
    return m_nxproxyBinary;
}

void QVDNXBackend::setNxproxyBinary(const QString &nxproxy_binary) {
    m_nxproxyBinary = nxproxy_binary;
}

void QVDNXBackend::start(QTcpSocket *socket) {
    qDebug() << "Backend starting";

    if (m_nxproxyBinary.isEmpty()) {
        // PathTools::findBin() found nothing: fail now instead of starting a
        // process with an empty name and waiting for the server to give up.
        const QString app_dir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
        const QString msg = tr("nxproxy was not found (looked in %1, its \"bin\" subfolder and the standard install folders)").arg(app_dir);
        qCritical() << msg;
        emit failed(BackendError::NotFound, msg);
        return;
    }

    m_qvd_connection_socket = socket;
    m_x_server_launcher.start();
}

void QVDNXBackend::stop() {
    qInfo() << "Stopping NXProxy";

    if (m_process.state() != QProcess::NotRunning) {
        // Antes de parar el X propio (macOS/Windows), como en XServerClosedByUser: si cae primero,
        // nxproxy ve la perdida del X y saca el dialogo.
        // Cierre con nxproxy aun vivo (cancelar, SIGTERM): con SIGTERM nxproxy saca su dialogo
        // «The connection with the remote server was shut down» en un proceso aparte que queda
        // huerfano. Se mata en seco a el y a sus hijos, como en XServerClosedByUser.
#ifndef Q_OS_WIN
        QProcess::execute("/usr/bin/pkill", {"-KILL", "-P", QString::number(m_process.processId())});
#endif
        m_x_closed_by_user = true;  // fin pedido por nosotros: processFinished no lo toma por un fallo
        m_process.kill();
    }
    // The X server was started for this session only: end it with the session
    // (normal end, disconnection or error), the next connection starts its own.
    m_x_server_launcher.stop();

    m_nxproxy_options.reset();

    if (m_process.isOpen())
        m_process.close();

    if (m_forwarder)
        delete m_forwarder;

    m_forwarder = nullptr;

    if (m_proxy_listener.isListening())
        m_proxy_listener.close();
}

int64_t QVDNXBackend::bytesRead() {
    if (m_forwarder)
        return m_forwarder->getBytesAtoB();

    return 0;
}

int64_t QVDNXBackend::bytesWritten() {
    if (m_forwarder)
        return m_forwarder->getBytesBtoA();

    return 0;
}

void QVDNXBackend::connectionAccepted() {
    qDebug() << "NXProxy connected to listener, starting forwarder";

    QTcpSocket *connection = m_proxy_listener.nextPendingConnection();
    // nxproxy pone TCP_NODELAY en su extremo; este es el nuestro (como hacia QVD::Client::Proxy en Perl)
    connection->setSocketOption(QAbstractSocket::LowDelayOption, 1);

    if (m_forwarder)
        delete m_forwarder;

    m_forwarder = new SocketForwarder(this, *connection, *m_qvd_connection_socket);
    connect(m_forwarder, &SocketForwarder::dataTransferred, this, &QVDNXBackend::forwarderTransferred);
    emit started();
}

void QVDNXBackend::processStarted() {
    qInfo() << "NXproxy started";
}

void QVDNXBackend::processFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    qInfo() << "NXproxy exited with code " << exitCode << ", status " << exitStatus;

    if (m_x_closed_by_user) {
        m_x_closed_by_user = false;  // fin normal: el usuario cerro la ventana de la sesion
    } else if (exitCode != 0 || exitStatus != QProcess::ExitStatus::NormalExit) {
        m_x_server_launcher.stop();  // failed() puede destruir el backend
        if (m_linking_error_detected) {
            emit failed(BackendError::LinkingError, "Linking error detected");
        } else {
            emit failed(BackendError::UnknownError, QString("Process exited with code %1").arg(exitCode));
        }
    }

    stop();
    emit finished();
    emit processExited();
}

void QVDNXBackend::processError(QProcess::ProcessError error) {
    qInfo() << "Error running NXproxy: " << error;
    if (m_x_closed_by_user && error == QProcess::ProcessError::Crashed)
        return;  // lo matamos nosotros al cerrar el usuario la sesion; processFinished() termina limpio
    m_x_server_launcher.stop();  // failed() puede destruir el backend
    switch (error) {
        case QProcess::ProcessError::Crashed:
            emit failed(BackendError::Crash, "Proxy process crashed");
            break;
        case QProcess::ProcessError::FailedToStart:
            emit failed(BackendError::StartFailure, "Proxy process failed to start");
            break;
        case QProcess::ProcessError::ReadError:
            emit failed(BackendError::CommunicationFailure, "Proxy process failed to read");
            break;
        case QProcess::ProcessError::Timedout:
            emit failed(BackendError::CommunicationFailure, "Proxy process timeout");
            break;
        case QProcess::ProcessError::UnknownError:
            emit failed(BackendError::UnknownError, "Proxy process failed");
            break;
        case QProcess::ProcessError::WriteError:
            emit failed(BackendError::CommunicationFailure, "Proxy process failed to write");
            break;
    }

    stop();
    emit finished();
    emit processExited();
}

void QVDNXBackend::processStdoutReady() {
    QByteArray data = m_process.readAllStandardOutput();
    qInfo() << "Proxy OUT: " << data;
    emit standardOutput(data);
}

static QVDBackend::NXChannel str_to_channel(const QString &str) {
    QVDBackend::NXChannel ret = QVDBackend::NXChannel::Unknown;

    QString tmp = str.toLower().trimmed();

    if (tmp == "x11") {
        ret = QVDBackend::NXChannel::X11;
    } else if (tmp == "auxiliary x11") {
        ret = QVDBackend::NXChannel::X11Aux;
    } else if (tmp == "cups") {
        ret = QVDBackend::NXChannel::CUPS;
    } else if (tmp == "smb") {
        ret = QVDBackend::NXChannel::SMB;
    } else if (tmp == "http") {
        ret = QVDBackend::NXChannel::HTTP;
    } else if (tmp == "font") {
        ret = QVDBackend::NXChannel::Font;
    } else if (tmp == "file") {
        ret = QVDBackend::NXChannel::File;
    } else if (tmp == "slave") {
        ret = QVDBackend::NXChannel::Slave;
    }

    return ret;
}

void QVDNXBackend::processStderrReady() {
    const QString forwarding_str = "Info: Forwarding ";
    const QString listening_str = "Info: Listening to ";

    QRegularExpression forwarding_re("Forwarding (.*?) connections to (port|display) '(.*?)'");
    QRegularExpression listening_re("Listening to (.*?) connections on port '(.*?)'");
    QRegularExpression connection_established_re("Established X server connection");
    QRegularExpression terminated_re("Session: Session terminated");
    QRegularExpression linking_err_re("dyld: Library not loaded");

    QByteArray data = m_process.readAllStandardError();
    // qInfo() << "Proxy ERR: " << data;

    m_buffer.add(data);

    // m_buffer += data;
    //  int pos = -1;

    // while( (pos = m_buffer.indexOf('\n')) >= 0  ) {
    while (m_buffer.hasLine()) {
        QString line = m_buffer.getLine();

        // qInfo() << "Buffer is " << m_buffer.length() << "chars, line is up to " << pos;
        // QString line = m_buffer.left(pos);
        // m_buffer.remove(0, pos+1);

        // Examples:
        // Info: Forwarding multimedia connections to port 'tcp:localhost:40001'.
        // Info: Listening to slave connections on port 'tcp:localhost:63330'.

        qInfo() << "Proxy ERR Line: " << line;

        auto forwarding_match = forwarding_re.match(line);
        auto listening_match = listening_re.match(line);

        auto established_match = connection_established_re.match(line);
        auto terminated_match = terminated_re.match(line);

        auto linking_err_match = linking_err_re.match(line);

        if (forwarding_match.hasMatch()) {
            auto channel = str_to_channel(forwarding_match.captured(1));
            auto type = forwarding_match.captured(2);
            auto port_parts = forwarding_match.captured(3).split(':');

            if (type == "port") {
                if (port_parts[0] == "tcp") {
                    QString host = port_parts[1];
                    quint16 port = port_parts[2].toUShort();

                    qInfo() << "Backend is forwarding " << channel << " connections to TCP " << host << ":" << port;
                    emit forwardingRemoteConnectionsToTcpPort(channel, host, port);
                } else if (port_parts[0] == "unix") {
                    QString socket = port_parts[1];

                    qInfo() << "Backend is forwarding " << channel << " connections to UNIX socket " << socket;
                    emit forwardingRemoteConnectionsToUnixSocket(channel, socket);
                } else {
                    qWarning() << "Failed to parse port type: '" << port_parts[0] << "'. Line was: " << line;
                }
            } else {
                QString host = port_parts[0];
                quint16 display = port_parts[1].toUShort();

                qInfo() << "Backend is forwarding " << channel << " connections to X11 display " << host << ":" << display;
                emit forwardingRemoteConnectionsToDisplay(channel, host, display);
            }
        }

        if (listening_match.hasMatch()) {
            auto channel = str_to_channel(listening_match.captured(1));
            auto port_parts = listening_match.captured(2).split(':');

            if (port_parts[0] == "tcp") {
                quint16 port = port_parts[2].toUShort();

                qInfo() << "Backend is forwarding " << channel << " connections to TCP port " << port;
                emit listeningOnTcpPort(channel, port);
            } else if (port_parts[0] == "unix") {
                QString socket = port_parts[1];

                qInfo() << "Backend is forwarding " << channel << " connections to UNIX socket " << socket;
                emit listeningOnUnixSocket(channel, socket);
            } else {
                qWarning() << "Failed to parse port type: '" << port_parts[0] << "'. Line was: " << line;
            }
        }

        if (established_match.hasMatch()) {
            qInfo() << "Backend has established the connection";
            emit connectionEstablished();
        }

        if (terminated_match.hasMatch()) {
            qInfo() << "Connection terminated";
            emit connectionTerminated();
        }

        if (linking_err_match.hasMatch()) {
            qCritical() << "Linking error detected in nxproxy";
            m_linking_error_detected = true;
        }
    }

    emit standardError(data);
}

void QVDNXBackend::XServerReady() {
    auto nxproxy_args = QStringList({"-S"});

    nxproxy_args.append(QString("slave=%1").arg(slavePort()));

    qInfo() << m_parameters->printing();

    if (parameters()->printing()) {
#ifdef Q_OS_WIN
        nxproxy_args.append(QString("smb=%1").arg(smbPort()));
#elif defined(Q_OS_MACOS)
        // Added below, once the NX port is known (see the Q_OS_MACOS block before proxy_port).
#else
        nxproxy_args.append(QString("cups=%1").arg(cupsPort()));
#endif
    }

    if (parameters()->audio()) {
        nxproxy_args.append(QString("media=%1").arg(audioPort()));
    }

    QStringList nxproxy_extra_args;
    if (m_parameters) {
        // nxproxy session parameters (root=..., cache=..., type=...) are
        // conventionally written space-separated, the same way they'd be
        // passed on a command line (see qvd-client-qt#12, #77). Splitting
        // on "," alone left the whole string as a single malformed argv
        // token whenever a user configured it with spaces (the common
        // case) instead of commas, silently dropping every option. Accept
        // either separator so existing comma-separated configs keep working.
        nxproxy_extra_args = m_parameters->nxproxy_extra_args().split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
    }

#ifdef Q_OS_WIN
    // "root=..." in the .ini is a Linux convention (root=/tmp, always valid
    // there) that breaks on Windows two different ways: a literal "/tmp"
    // only resolves if this exact directory happens to already be
    // registered as a Cygwin installation root (it never is for a fresh
    // copy -- see PathTools::toNxProxyRootPath()), and even a
    // Windows-native "root=C:/..." override breaks nxproxy's own argument
    // parser at the drive-letter colon. Compute our own -- always valid,
    // needs no setup, and works whether this build is installed or
    // unzipped straight to a USB stick (qvd-client-qt#121) -- and drop any
    // "root=" the user configured instead of silently ignoring it.
    QString ourRoot = PathTools::toNxProxyRootPath(PathTools::getNxSessionDir());
    for (auto it = nxproxy_extra_args.begin(); it != nxproxy_extra_args.end(); ) {
        if (it->startsWith(QStringLiteral("root="))) {
            qWarning() << "Ignoring configured nxproxy" << *it << "-- Windows always uses its own session directory:" << ourRoot;
            it = nxproxy_extra_args.erase(it);
        } else {
            ++it;
        }
    }
    nxproxy_args << QStringLiteral("root=%1").arg(ourRoot);
    // Los puertos que abre nxproxy (slave, media, smb) solo los usa este
    // cliente: escuchar en 127.0.0.1 y no en todas las interfaces.
    nxproxy_args << QStringLiteral("loopback=1");
#endif

    if (nxproxy_extra_args.size() != 0) {
        nxproxy_args << nxproxy_extra_args;
    }

    qInfo() << "Starting listener at localhost";
    m_proxy_listener.listen(QHostAddress::LocalHost, 0);

    if (m_proxy_listener.serverPort() <= m_nx_proxy_port_offset) {
        // On Windows Server 2003 and earlier, random listening ports generates numbers from 1025 to 5000.
        // This is extremely likely to fall below the the minimum port used by NX, which is 4000.
        // In such a case, we'll obtain an usable port by hand.
        //
        // https://docs.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-bind

        qWarning() << "Tried listening on random port, got port " << m_proxy_listener.serverPort() << ", below for nxproxy offset " << m_nx_proxy_port_offset << ", applying workaround";

        m_proxy_listener.close();
        std::default_random_engine rng;
        std::uniform_int_distribution<quint16> rnd_port(m_nx_proxy_port_offset + 1, 65535);

        while (!m_proxy_listener.isListening()) {
            quint16 port = rnd_port(rng);

            qDebug() << "Trying port " << port;
            bool ret = m_proxy_listener.listen(QHostAddress::LocalHost, port);
            qDebug() << "Listening " << (ret ? "successful" : "failed, will try again.");
        }
    }

    qInfo() << "Listening at port " << m_proxy_listener.serverPort();

    const QString proxy_port = QString("localhost:%1").arg(m_proxy_listener.serverPort() - m_nx_proxy_port_offset);

    if (!m_nx_cookie.isEmpty()) {
        // nxproxy sends this cookie to nxagent and puts the one of the local X server (xauth) in place
        // of the cookie nxagent presents. In a private file and not in the arguments: those are
        // visible to every local user (ps) and go to the log.
        // QTemporaryFile: random name, created 0600.
        m_nxproxy_options.reset(new QTemporaryFile(QDir::tempPath() + "/qvd-nxproxy-XXXXXX.options"));
        const QByteArray line = "nx/nx,cookie=" + m_nx_cookie + ":" + proxy_port.section(':', 1).toLatin1() + "\n";
        if (!m_nxproxy_options->open() || m_nxproxy_options->write(line) != line.size() || !m_nxproxy_options->flush()) {
            qCritical() << "Could not write the nxproxy options file";
            m_nxproxy_options.reset();
            emit failed(BackendError::StartFailure, tr("Could not write the nxproxy options file"));
            return;
        }
        nxproxy_args.append(QString("options=%1").arg(m_nxproxy_options->fileName()));
    }

#ifdef Q_OS_MACOS
    if (parameters()->printing()) {
        // macOS starts cupsd on demand through launchd and only gives it the local socket:
        // nothing listens on TCP 631, so "cups=631" is always refused. The socket also wakes
        // cupsd up when the VM asks for the printers. nxproxy reads the text after the last
        // ':' of each option as the NX port, so the path needs the same ":port" suffix.
        nxproxy_args.append(QString("cups=unix:/private/var/run/cupsd:%1").arg(proxy_port.section(':', 1)));
    }
#endif
    nxproxy_args.append(proxy_port);

    qInfo() << "Starting process " << nxproxyBinary() << " with arguments " << nxproxy_args << QString(" against display on 127.0.0.1:%1").arg(m_x_server_launcher.display());

    auto env = QProcessEnvironment::systemEnvironment();

    qInfo() << "Passing " << QCoreApplication::applicationFilePath() << " as NX_CLIENT";

    env.insert("NX_CLIENT", QCoreApplication::applicationFilePath());

#ifdef Q_OS_MACOS
    // Una app lanzada desde Finder arranca con PATH=/usr/bin:/bin:..., sin xauth. nxproxy ejecuta "xauth"
    // (parche nxcomp-macos-auth-use-xauth) para leer la cookie del servidor X: el de la app va junto al
    // ejecutable (Contents/MacOS). /opt/X11/bin solo se anade si no hay servidor X propio.
    {
        QStringList path_dirs = env.value("PATH").split(':', Qt::SkipEmptyParts);
        QStringList extras{ QCoreApplication::applicationDirPath() };
        if (!m_x_server_launcher.ownsServer()) {
            extras.prepend("/opt/X11/bin");
        }
        for (const QString &extra : extras) {
            if (!path_dirs.contains(extra)) {
                path_dirs.prepend(extra);
            }
        }
        env.insert("PATH", path_dirs.join(':'));
    }
    if (m_x_server_launcher.ownsServer()) {
        // El cliente fija DISPLAY y la cookie del servidor que ha lanzado; no se hereda nada del entorno.
        env.insert("DISPLAY", m_x_server_launcher.displayName());
        env.insert("XAUTHORITY", m_x_server_launcher.xauthorityFile());
    } else if (!m_x_server_launcher.displayName().isEmpty()) {
        env.insert("DISPLAY", m_x_server_launcher.displayName());
    }
#endif

#ifdef Q_OS_WIN
    env.insert("DISPLAY", QString("127.0.0.1:%1").arg(m_x_server_launcher.display()));
    env.insert("NX_ROOT", qgetenv("LOCALAPPDATA"));
#endif

    m_process.setProcessEnvironment(env);

    // qputenv("DISPLAY", QString("127.0.0.1:%1").arg( m_x_server_launcher.display() ).toUtf8());
    qInfo() << "DISPLAY = " << env.value("DISPLAY", "[none]");
    m_linking_error_detected = false;
    m_process.start(nxproxyBinary(), nxproxy_args);
}

void QVDNXBackend::XServerClosedByUser() {
    // Matar nxproxy en seco antes de que detecte la perdida del X y saque su dialogo
    // («The connection with the remote server was shut down»).
    qInfo() << "Session window closed by the user, stopping nxproxy";
    m_x_closed_by_user = true;
    if (m_process.state() != QProcess::NotRunning) {
        // nxproxy deja un proceso hijo: matarlo tambien, si no queda huerfano.
        QProcess::execute("/usr/bin/pkill", {"-KILL", "-P", QString::number(m_process.processId())});
        m_process.kill();
    }
    else
        processFinished(0, QProcess::NormalExit);
}

void QVDNXBackend::XServerFailed(const QString &error) {
    qCritical() << "X server failed: " << error;
    m_x_server_launcher.stop();
    emit failed(QVDBackend::XServerFailed, error);
}
