#include "qvdxfreerdpbackend.h"

#include <QCoreApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QtGlobal>
#include <random>

#include "helpers/pathtools.h"
#include "helpers/portallocator.h"

QVDXfreerdpBackend::QVDXfreerdpBackend(QObject *parent) : QVDBackend(parent) {
    QObject::connect(&m_proxy_listener, &QTcpServer::newConnection, this, &QVDXfreerdpBackend::connectionAccepted);
    QObject::connect(&m_process, SIGNAL(started()), this, SLOT(processStarted()));
    QObject::connect(&m_process, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(processFinished(int, QProcess::ExitStatus)));
    QObject::connect(&m_process, SIGNAL(readyReadStandardError()), this, SLOT(processStderrReady()));
    QObject::connect(&m_process, SIGNAL(readyReadStandardOutput()), this, SLOT(processStdoutReady()));

    QObject::connect(&m_x_server_launcher, SIGNAL(running()), this, SLOT(XServerReady()));
    QObject::connect(&m_x_server_launcher, &XServerLauncher::failed, this, &QVDXfreerdpBackend::XServerFailed);
    setXfreerdpBinary(PathTools::findBin("xfreerdp"));

    setSlavePort(PortAllocator::findAvailablePort());
}

QVDXfreerdpBackend::~QVDXfreerdpBackend() {
}

QString QVDXfreerdpBackend::xfreerdpBinary() const {
    return m_xfreerdpBinary;
}

void QVDXfreerdpBackend::setXfreerdpBinary(const QString &xfreerdp_binary) {
    m_xfreerdpBinary = xfreerdp_binary;
}

void QVDXfreerdpBackend::start(QTcpSocket *socket) {
    qDebug() << "Backend starting";
    m_qvd_connection_socket = socket;
    m_x_server_launcher.start();
}

void QVDXfreerdpBackend::stop() {
    qInfo() << "Stopping xfreerdp";

    if (m_process.isOpen())
        m_process.close();

    if (m_forwarder)
        delete m_forwarder;

    m_forwarder = nullptr;

    if (m_proxy_listener.isListening())
        m_proxy_listener.close();
}

int64_t QVDXfreerdpBackend::bytesRead() {
    if (m_forwarder)
        return m_forwarder->getBytesAtoB();

    return 0;
}

int64_t QVDXfreerdpBackend::bytesWritten() {
    if (m_forwarder)
        return m_forwarder->getBytesBtoA();

    return 0;
}

void QVDXfreerdpBackend::connectionAccepted() {
    qDebug() << "Xfreerdp connected to listener, starting forwarder";

    QTcpSocket *connection = m_proxy_listener.nextPendingConnection();

    if (m_forwarder)
        delete m_forwarder;

    m_forwarder = new SocketForwarder(this, *connection, *m_qvd_connection_socket);
    connect(m_forwarder, &SocketForwarder::dataTransferred, this, &QVDXfreerdpBackend::forwarderTransferred);
    emit started();
}

void QVDXfreerdpBackend::processStarted() {
    qInfo() << "Xfreerdp started";
}

void QVDXfreerdpBackend::processFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    qInfo() << "Xfreerdp exited with code " << exitCode << ", status " << exitStatus;

    // Exit code 12 not an error it means:
    // ERRINFO_LOGOFF_BY_USER (0x0000000C):The disconnection was initiated by the user logging off their session on the server.\n
    if ((exitCode != 0 && exitCode != 12) || exitStatus != QProcess::ExitStatus::NormalExit) {
        if (m_linking_error_detected) {
            emit failed(BackendError::LinkingError, "Linking error detected");
        } else {
            emit failed(BackendError::UnknownError, QString("Process exited with code %1").arg(exitCode));
        }
    }

    /* TODO see where to send this see qvdnxbackend */
    emit connectionTerminated();
    stop();
    emit finished();
    emit processExited();
}

void QVDXfreerdpBackend::processError(QProcess::ProcessError error) {
    qInfo() << "Error running Xfreerdp: " << error;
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

void QVDXfreerdpBackend::processStdoutReady() {
    QByteArray data = m_process.readAllStandardOutput();
    qInfo() << "Proxy OUT: " << data;
    emit standardOutput(data);
}

static QVDXfreerdpBackend::NXChannel str_to_channel(const QString &str) {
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

void QVDXfreerdpBackend::processStderrReady() {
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
            qCritical() << "Linking error detected in xfreerdp";
            m_linking_error_detected = true;
        }
    }

    emit standardError(data);
}

QString connectionSpeedToXfreerdpNetwork(QVDConnectionParameters::ConnectionSpeed speed) {
    switch (speed) {
        case QVDConnectionParameters::ConnectionSpeed::Modem:
        case QVDConnectionParameters::ConnectionSpeed::ISDN:
            return "modem";
        case QVDConnectionParameters::ConnectionSpeed::ADSL:
            return "broadband";
        case QVDConnectionParameters::ConnectionSpeed::WAN:
            return "wan";
        case QVDConnectionParameters::ConnectionSpeed::LAN:
        default:
            return "lan";
    }
}

void QVDXfreerdpBackend::XServerReady() {
    qInfo() << "Starting XServerReady";

    auto xfreerdp_args = QStringList({"/cert:ignore"});
    //    xfreerdp_args.append(QString("/log-level:DEBUG"));
    QString fullUser = m_parameters ? m_parameters->username() : QString();
    QString userOnly = fullUser.section('@', 0, 0);
    xfreerdp_args.append(QString("/u:%1").arg(userOnly));
    xfreerdp_args.append(QString("/p:%1").arg(m_parameters ? m_parameters->password() : QString()));
    qInfo() << (m_parameters ? m_parameters->printing() : false);

    if (m_parameters && m_parameters->printing()) {
        /* TODO */
        /*
        #ifdef Q_OS_WIN
            xfreerdp_args.append(QString("smb=%1").arg(smbPort()));
        #else
            xfreerdp_args.append(QString("cups=%1").arg(cupsPort()));
        #endif
        */
    }

    if (m_parameters && m_parameters->audio()) {
        qInfo() << "Audio enabled";
        xfreerdp_args.append(QString("/audio"));
    }

    if (m_parameters && m_parameters->microphone()) {
        qInfo() << "Microphone enabled";
        xfreerdp_args.append(QString("/microphone"));
    }

    if (m_parameters && m_parameters->fullscreen()) {
        qInfo() << "Fullscreen enabled";
        xfreerdp_args.append(QString("/f"));
    }

    // Clipboard is enabled by default in xfreerdp, but we can disable it
    qInfo() << "Clipboard enabled";
    xfreerdp_args.append(QString("/clipboard"));

    qInfo() << "Using dynamic resolution";
    xfreerdp_args.append(QString("/dynamic-resolution"));
    if (m_parameters && m_parameters->printing()) {
        qInfo() << "Printing enabled";
        xfreerdp_args.append(QString("/printer"));
    }

    QString networkProfile = m_parameters ? connectionSpeedToXfreerdpNetwork(m_parameters->connectionSpeed()) : QString();
    qInfo() << "Setting connection speed in xfreerdp from " << (m_parameters ? m_parameters->connectionSpeed() : -1) << " to xfreerdp network type" << networkProfile;
    xfreerdp_args.append(QString("/network:%1").arg(networkProfile));

    int idx = 0;
    const QStringList folders = m_parameters ? m_parameters->sharedFolders() : QStringList();
    for (const QString &folder : folders) {
        // Handle the case of shared folders with the same name, like /home/user/doc and /home/user2/doc
        QFileInfo info(folder);
        QString label = info.baseName().isEmpty() ? QString("shared%1").arg(idx) : QString("%1_%2").arg(info.baseName()).arg(idx);
        xfreerdp_args.append(QString("/drive:%1,%2").arg(label, folder));
        ++idx;
    }

    const auto usbDevices = m_parameters ? m_parameters->sharedUsbDevices() : QList<USBDevice>();
    for (const USBDevice &dev : usbDevices) {
        // Assuming USBDevice has vendorId() and productId() returning hex strings or ints
        QString vendor = QString::number(dev.vendorId(), 16).rightJustified(4, '0');
        QString product = QString::number(dev.productId(), 16).rightJustified(4, '0');
        xfreerdp_args.append(QString("/usb:id,dev:%1:%2").arg(vendor, product));
    }

    QStringList xfreerdp_extra_args;
    if (m_parameters) {
        xfreerdp_extra_args = m_parameters->xfreerdp_extra_args().split(",");
    }

    qInfo() << "Starting listener at localhost";
    m_proxy_listener.listen(QHostAddress::LocalHost, 0);

    if (m_proxy_listener.serverPort() <= m_xfreerdp_port_offset) {
        // On Windows Server 2003 and earlier, random listening ports generates numbers from 1025 to 5000.
        // This is extremely likely to fall below the the minimum port used by NX, which is 4000.
        // In such a case, we'll obtain an usable port by hand.
        //
        // https://docs.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-bind

        qWarning() << "Tried listening on random port, got port " << m_proxy_listener.serverPort() << ", below for xfreerdp offset " << m_xfreerdp_port_offset << ", applying workaround";

        m_proxy_listener.close();
        std::default_random_engine rng;
        std::uniform_int_distribution<quint16> rnd_port(m_xfreerdp_port_offset + 1, 65535);

        while (!m_proxy_listener.isListening()) {
            quint16 port = rnd_port(rng);

            qDebug() << "Trying port " << port;
            bool ret = m_proxy_listener.listen(QHostAddress::LocalHost, port);
            qDebug() << "Listening " << (ret ? "successful" : "failed, will try again.");
        }
    }

    qInfo() << "Listening at port " << m_proxy_listener.serverPort();

    qInfo() << "Starting process " << xfreerdpBinary() << " with arguments " << xfreerdp_args << QString(" against display on 127.0.0.1:%1").arg(m_x_server_launcher.display());

    auto env = QProcessEnvironment::systemEnvironment();

    qInfo() << "Passing " << QCoreApplication::applicationFilePath() << " as XFREERDP_CLIENT";

    env.insert("XFREERDP_CLIENT", QCoreApplication::applicationFilePath());

#ifdef Q_OS_WIN
    env.insert("DISPLAY", QString("127.0.0.1:%1").arg(m_x_server_launcher.display()));
    env.insert("XFREERDP_ROOT", qgetenv("LOCALAPPDATA"));
#endif

    m_process.setProcessEnvironment(env);
    xfreerdp_args.append(QString("/v:127.0.0.1:%1").arg(m_proxy_listener.serverPort()));

    qInfo() << "DISPLAY = " << env.value("DISPLAY", "[none]");
    qInfo() << "xfreerdp_args = " << xfreerdp_args;

    //    if ( xfreerdp_extra_args.size() != 0 ) {
    //        xfreerdp_args << xfreerdp_extra_args;
    //    }

    m_linking_error_detected = false;
    m_process.start(xfreerdpBinary(), xfreerdp_args);
    /* TODO review how it is done in nxbackend */
    emit connectionEstablished();
}

void QVDXfreerdpBackend::XServerFailed(const QString &error) {
    qCritical() << "X server failed: " << error;
    emit failed(QVDBackend::XServerFailed, error);
}
