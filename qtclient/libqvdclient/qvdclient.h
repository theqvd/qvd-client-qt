#ifndef QVDCLIENT_H
#define QVDCLIENT_H

#include <QMap>
#include <QObject>
#include <QProcess>
#include <QSize>
#include <QSslCertificate>
#include <QSslSocket>
#include <QTcpServer>

#include "QSettings"
#include "backends/qvdbackend.h"
#include "qvdclient_global.h"
#include "qvdconnectionparameters.h"
#include "qvdhttp.h"
#include "slaveclient/qvdslaveclient.h"
#include "socketforwarder.h"
#include "usbip/usbhotplugmonitor.h"

class ConnectAudio;

class LIBQVDCLIENT_EXPORT QVDClient : public QObject {
    Q_OBJECT
   public:
    enum VMState {
        Stopped,
        Starting,
        Running
    };

    typedef struct VMInfo {
        QString name;
        int id;
        bool blocked;
        VMState state;
        QString protocol;
    } VMInfo;

    typedef struct AuthToken {
        QString auth_token;
        int auth_params_id = 0;
    } AuthToken;

    typedef struct UserAuthInfo {
        QString login;
    } UserAuthInfo;

    typedef enum ConnectionError {
        None,
        AuthenticationError,  // bad pw
        Timeout,              // command is taking too long
        VMStartError,         // vm failed to start
        ProtocolError,        // error in the protocol -- bad JSON for example
        ServerBlocked,        // Server has been blocked by the admin
        ServerError,          // Server returns an error
        XServerError,         // X server failed to start
        BackendError,         // Backend failed
        Unexpected            // unforseen error that is not specifically handled

    } ConnectionError;

   private:
    QSslSocket *m_socket = Q_NULLPTR;
    QVDHTTP *m_http = Q_NULLPTR;

    QVDBackend *m_backend = nullptr;

    QNetworkRequest createRequest(const QUrl &url);

    QVDConnectionParameters *m_parameters = nullptr;

    bool checkReply(QVDNetworkReply *reply);
    QVDSlaveClient *createSlaveClient();
    QList<QVDSlaveClient *> m_active_slave_clients;
    QString m_slave_key;  // Slave key used for slave channel authentication
    quint16 m_slave_port = 0;

    // --- USB plug & play support (issue #38) ---
    // Runs only while a VM session is active and usb_reattach_enable is set.
    UsbHotplugMonitor *m_usb_hotplug_monitor = nullptr;
    // busid -> "vvvv:pppp" of devices shared during this session ("" for raw
    // busid shares, which are matched by busid only)
    QMap<QString, QString> m_session_shared_usb;
    // Devices that were shared, got physically unplugged, and are waiting to
    // be re-shared when they reappear. Same key/value scheme as above.
    QMap<QString, QString> m_pending_usb_reattach;
    void startUsbHotplugMonitor();
    void stopUsbHotplugMonitor();

    // macOS (#6): con audio comprimido, el PulseAudio propio se arranca y se espera a que escuche
    // ANTES de lanzar nxproxy. La VM conecta su tunel de audio en cuanto empieza la sesion y no
    // reintenta: si el PulseAudio aun no escucha, el audio se pierde para toda la sesion.
    ConnectAudio *m_local_audio = nullptr;
    bool m_backend_start_pending = false;
    void startLocalAudioThenBackend();
    void startPendingBackend();
    void stopLocalAudio();

   public:
    explicit QVDClient(QObject *parent = nullptr);
    ~QVDClient() override;

    QString getNXProxy() const;

    void setNXProxy(const QString &proxy);

    /**
     * @brief Returns the socket being used for the connection
     * @return The socket being used for the connection
     *
     * This function is mainly intended for retrieving socket status and error information.
     */
    QTcpSocket *getSocket();

    QSettings settings_cert;  // Declaración global

    void connectToQVD();
    void requestVMList();
    void listApplications();
    void ping();
    void stopVM(int id);
    void connectToVM(int id);
    void authenticateUser();
    void createAuthToken();

    void handle_printer();

    QVDConnectionParameters *parameters() const;
    void setParameters(QVDConnectionParameters *parameters);

    QVDBackend *getBackend() const;
    void setBackend(QVDBackend *backend);

   signals:
    /**
     * @brief Connected to the QVD server
     * This is the first connection stage: a connection was made to the port.
     */
    void connectionEstablished();

    /**
     * @brief vmPoweredDown
     * @param id
     * A VM was powered down
     */
    void vmPoweredDown(int id);

    /**
     * @brief connectionCompleted
     * A VM was connected to. The user should be looking at a functional desktop.
     */
    void vmConnected(int id);

    /**
     * @brief The server accepted the connection to the VM and the backend is starting the session
     */
    void sessionStarting();

    void connectionError(QVDClient::ConnectionError error, QString error_text);

    /**
     * @brief Connection terminated
     *
     * The connection to the QVD server was closed, either due to the user disconnecting,
     * or an error.
     */
    void connectionTerminated();

    /**
     * @brief Virtual Machine list received
     * @param vm_list List of virtual machines
     *
     * If there's more than one machine that can be connected to, this event will be emitted.
     *
     */
    void vmListReceived(const QList<QVDClient::VMInfo> &vm_list);
    void authTokenReceived(const QVDClient::AuthToken &token);
    void userAuthInfoReceived(const QVDClient::UserAuthInfo &info);
    void socketError(QAbstractSocket::SocketError error);
    void sslErrors(const QList<QSslError> &errors, const QList<QSslCertificate> &cert_chain, bool &continue_connection);
    void hostFound();
    void socketStateChanged(QAbstractSocket::SocketState socketState);
    void pingReplyReceived(const QString &reply);
    void finished();

   private slots:
    void qvd_sslErrors(const QList<QSslError> &errors);
    void qvd_connectionEstablished();
    void qvd_vmListDownloaded();
    void qvd_vmProcessing();
    void qvd_vmPoweredDown();
    void qvd_vmConnected();
    void qvd_authTokenReceived();
    void qvd_userAuthInfoReceived();
    void qvd_pong();
    void qvd_socketError(QAbstractSocket::SocketError error);
    void qvd_hostFound();
    void qvd_socketStateChanged(QAbstractSocket::SocketState socketState);
    void backend_listeningOnTcp(QVDBackend::NXChannel channel, quint16 port);
    void backend_connectionEstablished();
    void backend_failed(QVDBackend::BackendError error, const QString &description);
    void slave_success(const QVDSlaveCommand &cmd);
    void slave_failure(const QVDSlaveCommand &cmd);
    void slave_done();
    void usb_deviceAdded(const QString &busid, const QString &vendorId, const QString &productId);
    void usb_deviceRemoved(const QString &busid, const QString &vendorId, const QString &productId);

   public slots:

    void disconnectFromQVD();
};

#endif  // QVDCLIENT_H
