#include "qvdclient.h"
#include "credentialprovider.h"

#include <algorithm>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QSysInfo>
#include <QTcpServer>
#include <QTimer>
#include <QTimeZone>
#include <QUrlQuery>
#include <QtDebug>

#include "backends/qvdbackend.h"
#include "qvdhttp.h"
#include "qvdnetworkreply.h"
#include "slaveclient/commands/connectaudio.h"
#include "slaveclient/qvdslaveclient.h"
#include "usbip/usbdevicelist.h"

/**
 * @brief The QVDClient class
 *
 * Handles connecting to a QVD server.
 */

// Hay que arrancar el PulseAudio propio del cliente cuando hay audio. En macOS siempre (no hay servidor del
// sistema al que nxproxy pueda reenviar el audio sin comprimir); en Linux y Windows solo con compresion.
static bool localAudioWanted(const QVDConnectionParameters *params) {
    if (!params->audio())
        return false;
#ifdef Q_OS_MACOS
    return true;
#else
    return params->audioCompression();
#endif
}

static QString speedToString(QVDConnectionParameters::ConnectionSpeed s) {
    switch (s) {
        case QVDConnectionParameters::ConnectionSpeed::Modem:
            return "modem";
        case QVDConnectionParameters::ConnectionSpeed::ISDN:
            return "isdn";
        case QVDConnectionParameters::ConnectionSpeed::ADSL:
            return "adsl";
        case QVDConnectionParameters::ConnectionSpeed::WAN:
            return "wan";
        case QVDConnectionParameters::ConnectionSpeed::LAN:
            return "lan";
        case QVDConnectionParameters::ConnectionSpeed::Local:
            return "local";
    }

    // Avoid build warning -- this should never be reached.
    qCritical() << "Can't convert speed " << s << " to string, new constant? Please fix me! Assuming ADSL.";
    return "adsl";
}

QVDClient::QVDClient(QObject *parent) : QObject(parent) {
    qRegisterMetaType<QVDClient::AuthToken>("QVDClient::AuthToken");
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX) || defined(Q_OS_WIN)
    // Cmd-Q con la sesion abierta: sin esto el PulseAudio local seguiria vivo en el puerto de audio
    if (QCoreApplication::instance() != nullptr) {
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &QVDClient::stopLocalAudio);
    }
#endif
}

QTcpSocket *QVDClient::getSocket() {
    return m_socket;
}

QVDBackend *QVDClient::getBackend() const {
    return m_backend;
}

void QVDClient::setBackend(QVDBackend *backend) {
    // A replaced backend must not reach this client any more (its finished() would end the new session).
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = backend;

    connect(m_backend, &QVDBackend::listeningOnTcpPort, this, &QVDClient::backend_listeningOnTcp);
    connect(m_backend, &QVDBackend::connectionEstablished, this, &QVDClient::backend_connectionEstablished);
    connect(m_backend, &QVDBackend::finished, this, &QVDClient::disconnectFromQVD);
    connect(m_backend, &QVDBackend::failed, this, &QVDClient::backend_failed);
}

QNetworkRequest QVDClient::createRequest(const QUrl &url) {
    QNetworkRequest req = QNetworkRequest(url);

    // Authentication logic: Basic (user/pass) or Bearer (token)
    if (m_parameters) {
        QString username = m_parameters->username();
        QString password = m_parameters->password();
        QString token = m_parameters->token();
        if (!username.isEmpty() && !password.isEmpty()) {
            QString concat = username + ":" + password + m_parameters->secondFactor();
            QByteArray authdata = concat.toLocal8Bit().toBase64();
            QString headerdata = "Basic " + authdata;
            req.setRawHeader("Authorization", headerdata.toLocal8Bit());
        } else if (!token.isEmpty()) {
            QString headerdata = "Bearer " + token;
            req.setRawHeader("Authorization", headerdata.toLocal8Bit());
        }
    }

    req.setRawHeader("User-Agent", "QVDClient Qt/0.01 (Linux)");

    auto env = QProcessEnvironment::systemEnvironment();
    // Use the org/app identity set once in main.cpp (QVDProject/QVD_Client)
    // instead of a hardcoded literal, so this reads the SAME .ini file as
    // the rest of the app (qvd-client-qt#79 Bug 3: this used to point at a
    // stray "Qindel/QVD Client" file that nothing else ever wrote to).
    QSettings settings;
    QString sKey = "envvar";
    settings.beginGroup("Params");
    int size = settings.beginReadArray("QVDEnvVar");
    for (int p = 0; p < size; ++p) {
        settings.setArrayIndex(p);
        if (settings.value(sKey).value<QString>().length() != 0) {
            req.setRawHeader("Auth-" + settings.value(sKey).value<QString>().toLatin1().toHex().trimmed(), env.value(settings.value(sKey).value<QString>()).toUtf8().toBase64().trimmed());
        }
    }
    settings.endArray();
    settings.endGroup();

    return req;
}

QVDConnectionParameters *QVDClient::parameters() const {
    return m_parameters;
}

void QVDClient::setParameters(QVDConnectionParameters *parameters) {
    if (!m_parameters) {
        m_parameters = parameters;
    } else if (parameters) {
        m_parameters->fromVariantMap(parameters->toVariantMap());
    }
}

bool QVDClient::checkReply(QVDNetworkReply *reply) {
    Q_ASSERT(reply);

    int http_code = reply->attribute(QNetworkRequest::Attribute::HttpStatusCodeAttribute).toInt();
    if (http_code == 401) {
        const QString extension_message = CredentialProviderRegistry::instance().authenticationFailedMessage();
        emit connectionError(ConnectionError::AuthenticationError,
                             extension_message.isEmpty() ? QString("Incorrect username or password.") : extension_message);
        disconnectFromQVD();
        return false;
    } else if (http_code == 404) {
        emit connectionError(ConnectionError::ProtocolError, "QVD command unrecognized. Validate the parameters or if it is a QVD server.");
        disconnectFromQVD();
        return false;
    } else if (http_code == 503) {
        emit connectionError(ConnectionError::ServerBlocked, "Server blocked");
        disconnectFromQVD();
        return false;
    } else if (http_code >= 500 && http_code < 600) {
        emit connectionError(ConnectionError::ProtocolError, "Server failure.");
        disconnectFromQVD();
        return false;
    } else if (http_code != 200 && http_code != 101) {
        emit connectionError(ConnectionError::ProtocolError, "Unexpected HTTP code " + QString::number(http_code));
        disconnectFromQVD();
        return false;
    }

    return true;
}

void QVDClient::connectToQVD() {
    qInfo() << "Connecting!";

    m_socket = new QSslSocket(this);
    m_socket->setPeerVerifyMode(QSslSocket::QueryPeer);

    m_http = new QVDHTTP(*m_socket, this);

    auto m_host = m_parameters ? m_parameters->host() : QString();
    auto m_port = m_parameters ? m_parameters->port() : 0;

    connect(m_socket, SIGNAL(encrypted()), this, SLOT(qvd_connectionEstablished()));
    connect(m_socket, SIGNAL(sslErrors(QList<QSslError>)), this, SLOT(qvd_sslErrors(QList<QSslError>)));
    connect(m_socket, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(qvd_socketError(QAbstractSocket::SocketError)));
    connect(m_socket, SIGNAL(hostFound()), this, SLOT(qvd_hostFound()));
    connect(m_socket, SIGNAL(stateChanged(QAbstractSocket::SocketState)), this, SLOT(qvd_socketStateChanged(QAbstractSocket::SocketState)));

    m_socket->connectToHostEncrypted(m_host, m_port);

    if (!m_socket->waitForConnected(20000)) {
        m_socket->close();
    }
}

void QVDClient::requestVMList() {
    QUrl url = QUrl("https://localhost/");
    url.setPath("/qvd/list_of_vm");

    QNetworkRequest req = createRequest(url);

    req.setRawHeader(QByteArray("Accept"), QByteArray("application/json"));

    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, SIGNAL(finished()), this, SLOT(qvd_vmListDownloaded()));
}

void QVDClient::authenticateUser() {
    QUrl url = QUrl("https://localhost/");
    url.setPath("/qvd/authenticate_user");

    QNetworkRequest req = createRequest(url);
    req.setRawHeader(QByteArray("Accept"), QByteArray("application/json"));

    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, SIGNAL(finished()), this, SLOT(qvd_userAuthInfoReceived()));
}

void QVDClient::qvd_userAuthInfoReceived() {
    QVDNetworkReply *reply = qobject_cast<QVDNetworkReply *>(sender());
    if (!reply) {
        emit finished();
        return;
    }
    QByteArray data = reply->readAll();
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        emit finished();
        return;
    }
    QJsonObject obj = doc.object();
    UserAuthInfo info;
    info.login = obj.value("login").toString();
    emit userAuthInfoReceived(info);
    emit finished();
}

void QVDClient::ping() {
    QUrl url = QUrl("https://localhost/");
    url.setPath("/qvd/ping");

    QNetworkRequest req = createRequest(url);
    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, SIGNAL(finished()), this, SLOT(qvd_pong()));
}

void QVDClient::handle_printer() {
    QUrl url = QUrl("https://localhost/");
    url.setPath("/printer");

    QNetworkRequest req = createRequest(url);
    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, &QVDNetworkReply::finished, this, [ret]() { ret->deleteLater(); });
}

void QVDClient::stopVM(int id) {
    QUrl url = QUrl("https://localhost/qvd/stop_vm");
    QUrlQuery query;

    query.addQueryItem("id", QString::number(id));
    url.setQuery(query);

    QNetworkRequest req = createRequest(url);
    req.setRawHeader(QByteArray("Connection"), QByteArray("Upgrade"));
    req.setRawHeader(QByteArray("Upgrade"), QByteArray("QVD/1.0"));

    qInfo() << "Making request, url " << url;

    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, &QVDNetworkReply::processing, this, &QVDClient::qvd_vmProcessing);
    connect(ret, &QVDNetworkReply::finished, this, [this, id, ret]() {
        qInfo() << "Powerdown completed";
        ret->disconnect();
        ret->deleteLater();
        emit vmPoweredDown(id); });
}

void QVDClient::connectToVM(int id) {
    QUrl url = QUrl("https://localhost/qvd/connect_to_vm");
    QUrlQuery query;
    auto geometry = m_parameters ? m_parameters->geometry() : QSize(1024, 768);

    query.addQueryItem("id", QString::number(id));
    query.addQueryItem("qvd.client.type", "qt");  // Identify ourselves
    query.addQueryItem("qvd.client.keyboard", m_parameters ? m_parameters->keyboard() : QString());
    // The VMA decides the printing channel (smb vs cups) and flavor (cifs vs
    // ipp) comparing qvd.client.os against the literal "windows".
    // QSysInfo::kernelType() returns "winnt" on Windows, which made the server
    // pick the CUPS/IPP path while the Windows client only opens the SMB
    // channel, breaking printer redirection. Send "windows" as the classic
    // client did.
#ifdef Q_OS_WIN
    query.addQueryItem("qvd.client.os", "windows");
#else
    query.addQueryItem("qvd.client.os", QSysInfo::kernelType());
#endif
    query.addQueryItem("qvd.client.nxagent.extra_args", m_parameters ? m_parameters->nxagent_extra_args() : QString());
#ifndef Q_OS_WIN
    // nxproxy can use the cookie of nxagent (qvd#6182). Not on Windows yet: its nxcomp (Cygwin)
    // reads the cookie of VcXsrv with NX_SYSTEM/bin/nxauth, which the client does not ship.
    query.addQueryItem("qvd.client.nx.cookie", "1");
#endif
    query.addQueryItem("qvd.client.geometry", QString("%1x%2").arg(geometry.width()).arg(geometry.height()));
    query.addQueryItem("qvd.client.fullscreen", m_parameters && m_parameters->fullscreen() ? "1" : "0");
    query.addQueryItem("qvd.client.printing.enabled", m_parameters && m_parameters->printing() ? "1" : "0");
    query.addQueryItem("qvd.client.usb.enabled", m_parameters && m_parameters->usb_forwarding() ? "1" : "0");
    query.addQueryItem("qvd.client.usb.implementation", "USBIP");
    query.addQueryItem("qvd.client.link", m_parameters ? speedToString(m_parameters->connectionSpeed()) : "");
    query.addQueryItem("qvd.client.audio.sound.enable", m_parameters && m_parameters->audio() ? "1" : "0");
    query.addQueryItem("qvd.client.audio.microphone.enable", m_parameters && m_parameters->microphone() ? "1" : "0");
    query.addQueryItem("qvd.client.audio.compression.enable", m_parameters && m_parameters->audioCompression() ? "1" : "0");
    query.addQueryItem("qvd.client.timezone", m_parameters ? m_parameters->timezone() : QString());

    url.setQuery(query);

    QNetworkRequest req = createRequest(url);
    req.setRawHeader(QByteArray("Connection"), QByteArray("Upgrade"));
    req.setRawHeader(QByteArray("Upgrade"), QByteArray("QVD/1.0"));

    qInfo() << "Making request, url " << url;

    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, SIGNAL(processing()), this, SLOT(qvd_vmProcessing()));
    connect(ret, SIGNAL(finished()), this, SLOT(qvd_vmConnected()));
}

void QVDClient::disconnectFromQVD() {
    qDebug() << "Disconnecting from QVD";

    stopUsbHotplugMonitor();
    stopLocalAudio();

    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }

    for (auto slave : m_active_slave_clients) {
        qDebug() << "Stopping slave " << slave;
        // Stop synchronously: deleteLater() may never run if the application
        // quits right after disconnect, and stop() performs cleanup that must
        // not be skipped (e.g. USBIP unbind on Windows). stop() is idempotent.
        slave->stopCommand();
        slave->deleteLater();
    }

    m_active_slave_clients.clear();

    qInfo() << "Disconnected from QVD";
    emit connectionTerminated();
}

void QVDClient::qvd_connectionEstablished() {
    qInfo() << "In connectionEstablished()";

    // Por este socket va despues todo el NX (y el canal esclavo): sin Nagle, los mensajes cortos de
    // teclado y raton no esperan al ACK del anterior. El cliente Perl ya lo hacia (QVD::HTTPC) y el L7R
    // lo pone en su extremo. Se aplica con el socket conectado: antes de conectar Qt 5 lo ignora.
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);

    emit connectionEstablished();
}

void QVDClient::qvd_vmListDownloaded() {
    QVDNetworkReply *reply = qobject_cast<QVDNetworkReply *>(sender());
    if (!reply) {
        qCritical() << "Not a QNetworkReply!";
        return;
    }

    if (!checkReply(reply)) {
        return;
    }

    QByteArray json_data = reply->readAll();
    qInfo() << "JSON: " << json_data;

    QList<VMInfo> running_vms;

    QJsonParseError parse_error;
    QJsonDocument doc = QJsonDocument::fromJson(json_data, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        emit connectionError(ConnectionError::ProtocolError, "Failed to parse VM list: " + parse_error.errorString());
        disconnectFromQVD();
        return;
    }

    QJsonArray list = doc.array();
    for (auto value : list) {
        QJsonObject obj = value.toObject();
        qInfo() << "State: " << obj["state"].toString();

        VMInfo info;
        info.blocked = obj["blocked"].toBool();
        info.id = obj["id"].toInt();
        info.name = obj["name"].toString();
        info.protocol = obj.value("protocol").toString("nx");

        QString vmstate = obj["state"].toString();

        if (vmstate == "stopped") {
            info.state = VMState::Stopped;
        } else if (vmstate == "starting ") {
            info.state = VMState::Starting;
        } else if (vmstate == "running") {
            info.state = VMState::Running;
        }

        running_vms.append(info);
    }

    reply->deleteLater();

    emit vmListReceived(running_vms);
}

void QVDClient::qvd_vmProcessing() {
    qInfo() << "Processing...";
}

void QVDClient::qvd_vmPoweredDown() {
    qInfo() << "VM powered down";
}

void QVDClient::qvd_vmConnected() {
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) {
        qCritical() << "Not a QNetworkReply!";
        return;
    }

    int http_code = reply->attribute(QNetworkRequest::Attribute::HttpStatusCodeAttribute).toInt();
    qInfo() << "VM connected! Status " << http_code;

    // Only proceed if reply is OK (200)
    if (!checkReply(static_cast<QVDNetworkReply *>(reply))) {
        return;
    }

    if (reply->rawHeaderList().contains("X-QVD-Slave-Key")) {
        QString slave_key = reply->rawHeader("X-QVD-Slave-Key");
        qInfo() << "Server provided a slave channel key";  // el valor no va al log: autentica el canal esclavo
        m_slave_key = slave_key;
    }

    QByteArray nx_cookie;
    if (reply->hasRawHeader("X-QVD-NX-Cookie")) {
        nx_cookie = reply->rawHeader("X-QVD-NX-Cookie").trimmed();
        const bool hex = nx_cookie.size() == 32
            && std::all_of(nx_cookie.cbegin(), nx_cookie.cend(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        if (!hex) {
            qWarning() << "Ignoring a malformed nxagent cookie from the server";
            nx_cookie.clear();
        }
    }
    // el valor no va al log: da acceso al display de la sesion
    qInfo() << (nx_cookie.isEmpty() ? "Server did not provide an nxagent cookie" : "Server provided an nxagent cookie");

    if (!m_backend) {
        qCritical() << "QVDClient: m_backend is null in qvd_vmConnected!";
        return;
    }
    m_backend->setParameters(m_parameters);
    m_backend->setNxCookie(nx_cookie);

    if (m_parameters && localAudioWanted(m_parameters)) {
        qInfo() << (m_parameters->audioCompression() ? "Setting up compressed audio" : "Setting up uncompressed audio");
        quint16 temp_audio_port = 63731;  // TODO: generate dynamically
        m_backend->setAudioPort(temp_audio_port);
    }

    emit sessionStarting();
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX) || defined(Q_OS_WIN)
    if (m_parameters && localAudioWanted(m_parameters)) {
        startLocalAudioThenBackend();
        return;
    }
#endif
    m_backend->start(m_socket);
}

// macOS, Linux y Windows (#6): el PulseAudio local escucha en el puerto de audio antes de que nxproxy
// arranque; si no, nxproxy puede intentar conectar antes y recibir "Connection refused".
void QVDClient::startLocalAudioThenBackend() {
    stopLocalAudio();
    qInfo() << "Starting local PulseAudio before nxproxy";
    m_local_audio = new ConnectAudio(m_backend->audioPort());
    m_local_audio->setMicrophone(m_parameters->microphone());
    m_backend_start_pending = true;
    // commandSuccessful: el demonio ha cargado el .pa (module-native-protocol-tcp ya escucha en el
    // puerto) y ha dicho "Daemon startup complete"
    connect(m_local_audio, &QVDSlaveCommand::commandSuccessful, this, [this]() {
        qInfo() << "Local PulseAudio listening on port" << m_backend->audioPort();
        startPendingBackend();
    });
    connect(m_local_audio, &QVDSlaveCommand::commandFailed, this, [this]() {
        // Al parar el demonio al final de la sesion tambien llega un error (kill en Windows): ahi no hay
        // nada pendiente y el aviso confundia
        if (!m_backend_start_pending)
            return;
        qWarning() << "Local PulseAudio failed, starting the session without audio";
        startPendingBackend();
    });
    // Si el demonio no llega a arrancar (p. ej. el puerto esta ocupado y sale), la sesion no espera mas.
    // En Windows module-waveout tarda en cargar: se han medido 3,2 s hasta "Daemon startup complete".
#ifdef Q_OS_WIN
    const int ready_timeout_ms = 8000;
#else
    const int ready_timeout_ms = 3000;
#endif
    QTimer::singleShot(ready_timeout_ms, m_local_audio, [this, ready_timeout_ms]() {
        if (m_backend_start_pending)
            qWarning() << "Local PulseAudio not ready after" << ready_timeout_ms / 1000 << "s, starting the session anyway";
        startPendingBackend();
    });
    m_local_audio->run();
}

void QVDClient::startPendingBackend() {
    if (!m_backend_start_pending)
        return;
    m_backend_start_pending = false;
    if (!m_backend || !m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        qWarning() << "Session ended while waiting for the local PulseAudio";
        return;
    }
    m_backend->start(m_socket);
}

// --connect-to-vm no pasa por a.exec(), asi que aboutToQuit no llega: al salir de la app
// en plena sesion (Cmd-Q, Apple Event quit) el PulseAudio local quedaba huerfano.
QVDClient::~QVDClient() {
    stopLocalAudio();
}

void QVDClient::stopLocalAudio() {
    m_backend_start_pending = false;
    if (m_local_audio) {
        m_local_audio->stop();
        m_local_audio->deleteLater();
        m_local_audio = nullptr;
    }
}

void QVDClient::qvd_pong() {
    QVDNetworkReply *reply = qobject_cast<QVDNetworkReply *>(sender());
    QString result;
    bool pingOk = false;
    if (reply) {
        int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        result = QString::fromUtf8(reply->readAll()).trimmed();
        reply->deleteLater();
        // Accept 200 OK
        if (statusCode == 200) {
            pingOk = true;
        }
    }
    emit pingReplyReceived(pingOk ? result : QString());
}

void QVDClient::qvd_socketError(QAbstractSocket::SocketError error) {
    emit socketError(error);
}

void QVDClient::qvd_hostFound() {
    emit hostFound();
}

void QVDClient::qvd_socketStateChanged(QAbstractSocket::SocketState socketState) {
    emit socketStateChanged(socketState);
}

QVDSlaveClient *QVDClient::createSlaveClient() {
    auto slave = new QVDSlaveClient(m_slave_port, m_slave_key);
    connect(slave, &QVDSlaveClient::commandSuccessful, this, &QVDClient::slave_success);
    connect(slave, &QVDSlaveClient::commandFailed, this, &QVDClient::slave_failure);
    connect(slave, &QVDSlaveClient::finished, this, &QVDClient::slave_done);

    m_active_slave_clients.append(slave);

    return slave;
}

void QVDClient::backend_listeningOnTcp(QVDBackend::NXChannel channel, quint16 port) {
    if (channel == QVDBackend::Slave) {
        m_slave_port = port;

        if (m_parameters) {
            for (auto path : m_parameters->sharedFolders()) {
                qInfo() << "Sharing folder " << path << " with VM";

                auto slave = createSlaveClient();
                slave->shareFolderWithVM(path);
            }

            if (m_parameters->usb_forwarding()) {
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS) || defined(Q_OS_WIN)
                // Devices coming from the CLI/URI/env (vid:pid[@serial] specs,
                // USBDevice::deserialize) carry no sysfs location: busnum() and
                // devpath() are empty, so fullDevPath() would be "-" and every
                // sysfs operation in ShareUSBDevice would target a nonexistent
                // busid. The GUI never hits this because its device model is
                // populated from a real enumeration. Resolve such specs here
                // against the connected-device list (refreshBlocking(): on
                // macOS and Windows refresh() is asynchronous) before sharing. On Windows the busid is
                // the one of "usbipd state".
                UsbDeviceList connected_devices;
                bool enumerated = false;
#endif
                for (auto dev : m_parameters->sharedUsbDevices()) {
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS) || defined(Q_OS_WIN)
                    if (dev.busnum().isEmpty()) {
                        if (!enumerated) {
                            connected_devices.refreshBlocking();
                            enumerated = true;
                        }
                        bool found = false;
                        for (const auto &cand : connected_devices.getDevices()) {
                            if (cand.vendorId() == dev.vendorId() && cand.productId() == dev.productId() &&
                                (dev.serial().isEmpty() || cand.serial() == dev.serial())) {
                                dev = cand;
                                found = true;
                                break;
                            }
                        }
                        if (!found) {
                            qWarning() << "Shared USB device" << dev
                                       << "is not connected (no vid:pid/serial match in sysfs); skipping";
                            continue;
                        }
                    }
#endif
                    qInfo() << "Sharing USB device " << dev;

                    auto slave = createSlaveClient();
                    slave->shareUsbWithVM(dev);
                    m_session_shared_usb.insert(
                        dev.fullDevPath(),
                        QString::asprintf("%04x:%04x", dev.vendorId(), dev.productId()));
                }
                // Also share raw bus IDs if provided
                for (const auto &busid : m_parameters->sharedUsbBusids()) {
                    qInfo() << "Sharing USB busid " << busid;
                    auto slave = createSlaveClient();
                    slave->shareUsbBusIdWithVM(busid);
                    m_session_shared_usb.insert(busid, QString());
                }

                if (m_parameters->usbReattachEnable()) {
                    startUsbHotplugMonitor();
                }
            }

            // macOS, Linux y Windows: ya arrancado antes que nxproxy (startLocalAudioThenBackend)
            if (m_parameters->audio() && m_parameters->audioCompression() && !m_local_audio) {
                qInfo() << "Starting compressed audio";
                auto slave = createSlaveClient();
                // quint16 temp_audio_port = 63731;  // TODO: generate dynamically
                // quint16 system_audio_port = 4731; //

                // m_backend->setAudioPort(temp_audio_port);
                slave->connectCompressedAudio(m_backend->audioPort(), m_parameters->microphone());
            }
        }
    }
}

void QVDClient::backend_connectionEstablished() {
    qInfo() << "Backend established the connection";
    emit vmConnected(0);
}

void QVDClient::backend_failed(QVDBackend::BackendError error, const QString &description) {
    qCritical() << "Backend failed with error: " << error << ", " << description;
    disconnectFromQVD();

    if (error == QVDBackend::BackendError::XServerFailed) {
        emit connectionError(QVDClient::ConnectionError::XServerError, description);
    } else {
        emit connectionError(QVDClient::ConnectionError::BackendError, description);
    }
}

void QVDClient::slave_success(const QVDSlaveCommand &cmd) {
    qInfo() << "Slave command" << cmd << "completed";
}

void QVDClient::slave_failure(const QVDSlaveCommand &cmd) {
    qInfo() << "Slave command" << cmd << "failed";
}

void QVDClient::slave_done() {
    QVDSlaveClient *slave = qobject_cast<QVDSlaveClient *>(sender());

    if (slave == nullptr) {
        qCritical() << "slave_done called not from a QVDSlaveClient!";
        return;
    }

    m_active_slave_clients.removeAll(slave);
    // Stop synchronously before scheduling deletion; see disconnectFromQVD().
    slave->stopCommand();
    slave->deleteLater();
}

// --- USB plug & play support (issue #38) ---

void QVDClient::startUsbHotplugMonitor() {
    if (m_usb_hotplug_monitor) return;

    m_usb_hotplug_monitor = new UsbHotplugMonitor(this);
    connect(m_usb_hotplug_monitor, &UsbHotplugMonitor::deviceAdded, this, &QVDClient::usb_deviceAdded);
    connect(m_usb_hotplug_monitor, &UsbHotplugMonitor::deviceRemoved, this, &QVDClient::usb_deviceRemoved);

    if (!m_usb_hotplug_monitor->start()) {
        qWarning() << "USB hotplug monitor could not be started; automatic USB re-share disabled";
        delete m_usb_hotplug_monitor;
        m_usb_hotplug_monitor = nullptr;
        return;
    }
    qInfo() << "USB hotplug monitor started; will re-share" << m_session_shared_usb.keys()
            << "if unplugged and plugged back in";
}

void QVDClient::stopUsbHotplugMonitor() {
    if (m_usb_hotplug_monitor) {
        m_usb_hotplug_monitor->stop();
        delete m_usb_hotplug_monitor;
        m_usb_hotplug_monitor = nullptr;
    }
    m_session_shared_usb.clear();
    m_pending_usb_reattach.clear();
}

void QVDClient::usb_deviceRemoved(const QString &busid, const QString &vendorId, const QString &productId) {
    Q_UNUSED(vendorId)
    Q_UNUSED(productId)
    if (!m_session_shared_usb.contains(busid)) {
        return;  // not one of ours
    }
    // The kernel already tore the export down (the usbip-host stub closes the
    // socket and vhci on the VMA side detaches when the device vanishes), so
    // there is nothing to clean up: just remember it for when it comes back.
    m_pending_usb_reattach.insert(busid, m_session_shared_usb.take(busid));
    qInfo() << "Shared USB device" << busid << "was unplugged; will re-share it if it is plugged back in";
}

void QVDClient::usb_deviceAdded(const QString &busid, const QString &vendorId, const QString &productId) {
    if (m_pending_usb_reattach.isEmpty()) return;

    const QString vidpid = vendorId.toLower() + ":" + productId.toLower();

    // Match by physical port (busid) first, then by device identity (vid:pid)
    // in case it was plugged into a different port.
    QString match_key;
    // Same port: it must also be the same device (vid:pid), when we know which one it was. Another device plugged
    // into that port does not take its entry, which stays pending in case the right one comes back; it may still be
    // another pending device that moved ports, found below by vid:pid.
    const QString expected_here = m_pending_usb_reattach.value(busid);
    if (m_pending_usb_reattach.contains(busid) && (expected_here.isEmpty() || expected_here == vidpid)) {
        match_key = busid;
    } else {
        if (m_pending_usb_reattach.contains(busid)) {
            qInfo() << "USB device" << busid << "(" << vidpid << ") is not the one that was shared there ("
                    << expected_here << ")";
        }
        for (auto it = m_pending_usb_reattach.constBegin(); it != m_pending_usb_reattach.constEnd(); ++it) {
            if (!it.value().isEmpty() && it.value() == vidpid) {
                match_key = it.key();
                break;
            }
        }
    }
    if (match_key.isEmpty()) {
        return;  // brand-new device, never shared: do not auto-share it
    }

    // Only re-share devices that are still selected in the settings.
    bool still_selected = false;
    if (m_parameters) {
        for (const auto &dev : m_parameters->sharedUsbDevices()) {
            if (QString::asprintf("%04x:%04x", dev.vendorId(), dev.productId()) == vidpid) {
                still_selected = true;
                break;
            }
        }
        if (m_parameters->sharedUsbBusids().contains(busid) || m_parameters->sharedUsbBusids().contains(match_key)) {
            still_selected = true;
        }
    }

    const QString pending_vidpid = m_pending_usb_reattach.take(match_key);
    if (!still_selected) {
        qInfo() << "USB device" << busid << "(" << vidpid << ") reappeared but is no longer selected; not re-sharing";
        return;
    }

    qInfo() << "USB device" << busid << "(" << vidpid << ") reappeared; re-sharing with VM";
    m_session_shared_usb.insert(busid, pending_vidpid.isEmpty() ? pending_vidpid : vidpid);

    auto slave = createSlaveClient();
    slave->shareUsbBusIdWithVM(busid, vidpid);
}

void QVDClient::qvd_sslErrors(const QList<QSslError> &errors) {
    for (auto error : errors) {
        qInfo() << "SSL error: " << error.errorString();
    }

    bool continueConnection = false;
    emit sslErrors(errors, m_socket->peerCertificateChain(), continueConnection);

    if (continueConnection) {
        qInfo() << "Continuing, SSL errors accepted by user.";
    } else {
        qInfo() << "Aborting due to SSL errors";
        disconnectFromQVD();
    }
}

void QVDClient::listApplications() {
    QUrl url = QUrl("https://localhost/");
    url.setPath("/qvd/list_of_applications");

    QNetworkRequest req = createRequest(url);
    req.setRawHeader(QByteArray("Accept"), QByteArray("application/json"));

    QVDNetworkReply *ret = m_http->get(req);
    // You may want to add a dedicated slot for application list, but for now reuse vmListDownloaded
    connect(ret, SIGNAL(finished()), this, SLOT(qvd_vmListDownloaded()));
}

void QVDClient::createAuthToken() {
    QUrl url = QUrl("https://localhost/");
    url.setPath("/qvd/create_auth_token");

    QNetworkRequest req = createRequest(url);
    req.setRawHeader(QByteArray("Accept"), QByteArray("application/json"));

    QVDNetworkReply *ret = m_http->get(req);
    connect(ret, SIGNAL(finished()), this, SLOT(qvd_authTokenReceived()));
}

void QVDClient::qvd_authTokenReceived() {
    QVDNetworkReply *reply = qobject_cast<QVDNetworkReply *>(sender());
    if (!reply) {
        emit finished();
        return;
    }
    QByteArray data = reply->readAll();
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        emit finished();
        return;
    }
    QJsonObject obj = doc.object();
    AuthToken token;
    // The L7R builds the token with Perl's encode_base64, which appends a
    // trailing newline; trim it so the CLI JSON output carries a clean token.
    token.auth_token = obj.value("auth_token").toString().trimmed();
    token.auth_params_id = obj.value("auth_params_id").toInt();
    emit authTokenReceived(token);
    emit finished();
}
