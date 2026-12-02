#ifndef QVDXFREERDPBACKEND_H
#define QVDXFREERDPBACKEND_H

#include <QObject>
#include <QProcess>
#include <QStringBuilder>
#include <QTcpServer>

#include "helpers/linebuffer.h"
#include "qvdbackend.h"
#include "qvdclient_global.h"
#include "qvdconnectionparameters.h"
#include "socketforwarder.h"
#include "xserverlauncher.h"

class LIBQVDCLIENT_EXPORT QVDXfreerdpBackend : public QVDBackend {
    Q_OBJECT

   public:
    QVDXfreerdpBackend(QObject *parent = nullptr);
    virtual ~QVDXfreerdpBackend() override;

    QString xfreerdpBinary() const;
    void setXfreerdpBinary(const QString &xfreerdp_binary);

    virtual void start(QTcpSocket *socket) override;
    virtual void stop() override;
    virtual int64_t bytesRead() override;
    virtual int64_t bytesWritten() override;

   private slots:
    void connectionAccepted();

    void processStarted();
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void processError(QProcess::ProcessError error);
    void processStdoutReady();
    void processStderrReady();

    void XServerReady();
    void XServerFailed(const QString &error);

    void forwarderTransferred(int64_t a_to_b, int64_t b_to_a) {
        // Parameters intentionally reversed to match user point of view
        addTotalTraffic(b_to_a, a_to_b);
    }

   private:
    QString m_xfreerdpBinary = "/usr/bin/xfreerdp";

    QTcpSocket *m_qvd_connection_socket = nullptr;
    SocketForwarder *m_forwarder = nullptr;
    QTcpServer m_proxy_listener;
    XServerLauncher m_x_server_launcher;
    LineBuffer m_buffer;
    // QString m_buffer; // Buffer for nxproxy output, for output parsing

    int m_xfreerdp_port_offset = 4000;  // Offset not sure if needed

    // QProcess may emit events during destruction, such as handling the last messages emitted by the process.
    // The last declared member will be the first to be destroyed, so QProcess has to be last here, ensuring
    // the rest of the class is still there to deal with any last-time events.
    QProcess m_process;
};

#endif  // QVDXFREERDPBACKEND_H
