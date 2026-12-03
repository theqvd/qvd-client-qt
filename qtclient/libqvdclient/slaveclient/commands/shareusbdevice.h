#ifndef SHAREUSBDEVICE_H
#define SHAREUSBDEVICE_H

#include <QObject>
#include <QProcess>
#include <QTcpSocket>

#ifdef Q_OS_MACOS
#include <QLocalSocket>
#include <memory>

class QvdUsbipdClient;
#endif

#include "qvdslavecommand.h"
#include "socketforwarder.h"
#include "usbip/usbdevice.h"
#include "usbip/usbdevicelist.h"

class ShareUSBDevice : public QVDSlaveCommand {
    Q_OBJECT

   public:
    typedef enum {
        OK,
        BinaryNotFound,
        BinaryNotExecutable,
        BindFailed
    } Error;

    ShareUSBDevice(const USBDevice &dev);
    // Construct directly from a raw sysfs bus ID (e.g. "3-6.1.3.1"). expectedVidPid ("vvvv:pppp"): only share the
    // device at that bus ID if it is this one (macOS: the qvd-usbipd service checks it; reconnection, #141).
    explicit ShareUSBDevice(const QString &busid, const QString &expectedVidPid = QString());
    ~ShareUSBDevice() override;

    virtual void run();
    virtual void stop() override;  // Cleanup: release, unbind and rebind original driver

    QString usbipBinary() const { return m_usbip_command; }

    void setUsbipBinary(const QString binary) { m_usbip_command = binary; }

    Error error() const { return m_error; }

    QString busId() const;
    void setBusId(const QString &busId);

    bool export_usbip_device_to_socket(const QString &busid, int sock_fd);

   private slots:
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void http_finished();

   private:
    void setError(const Error &error) { m_error = error; }
    void captureOriginalDriver();
    // Prepare and send initial "devid speed" line, reading busnum/devnum/speed from sysfs using m_busid.
    // Returns true on success, false on failure. No signals emitted; caller handles errors.
    bool sendDeviceInfo(int sock_fd);

    QString m_busid = "";
    // Device expected at m_busid (0/0: any). macOS (the qvd-usbipd service) and Windows (usbipd state) refuse another one.
    quint16 m_expected_vid = 0;
    quint16 m_expected_pid = 0;
    QString m_usbip_command = "/usr/bin/usbip";
    Error m_error;

    // Original driver name (e.g. "usbhid", "uvcvideo") captured before unbinding.
    QString m_originalDriver;
    bool m_exported = false;  // Set true once usbip_sockfd written successfully
    bool m_stopped = false;   // Idempotent stop guard

    // QProcess may emit events during destruction, such as handling the last messages emitted by the process.
    // The last declared member will be the first to be destroyed, so QProcess has to be last here, ensuring
    // the rest of the class is still there to deal with any last-time events.
    QProcess m_usbip_process;

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    SocketForwarder *m_forwarder = nullptr;
    // OP_REQ_IMPORT handshake on the local USB/IP server, device info line to
    // the VMA and raw forwarding between both (#125). Emits the result.
    void startUsbipForwarding(QIODevice &usbip);
#endif

#ifdef Q_OS_MACOS
    // #141: connection to the qvd-usbipd service (XPC). Keeping it open keeps
    // the export alive; closing it makes the service release the device.
    std::unique_ptr<QvdUsbipdClient> m_usbipd;
    int m_usbip_fd = -1;          // descriptor from the service until m_usbip_local takes it
    QLocalSocket m_usbip_local;   // usbip session (one end of a socketpair) served by qvd-usbipd
#endif

#ifdef Q_OS_WIN
    QTcpSocket m_usbip_socket;

   private slots:
    void socketConnected();
    void socketError(QAbstractSocket::SocketError err);

#endif
};

QDebug operator<<(QDebug d, const ShareUSBDevice &dev);

#endif  // SHAREUSBDEVICE_H
