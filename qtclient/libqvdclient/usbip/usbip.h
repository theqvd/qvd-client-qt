#ifndef USBIP_H
#define USBIP_H

#include "qvdclient_global.h"
#include "usbip/usbdevice.h"
#include <QObject>
#include <QProcess>

class LIBQVDCLIENT_EXPORT UsbIp : public QObject
{
    Q_OBJECT

public:
    UsbIp();
    ~UsbIp();

    bool bindDevice(const USBDevice &dev);
    bool bindDeviceByBusID(QString id);
    bool bindDeviceByHardwareID(QString id);

    bool unbindDevice(const USBDevice &dev);
    bool unbindDeviceByBusID(QString id);
    bool unbindDeviceByHardwareID(QString id);

    quint16 getPort() const;

private slots:
#ifdef Q_OS_WIN
    void processStarted();
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void processStdoutReady();
    void processStderrReady();
#endif

private:

    QProcess* createProcess();
    #ifdef Q_OS_WIN
    int runElevated(const QStringList &args);
    // Try the privileged QvdUsbHelper service via named pipe.
    // op is "BIND" or "UNBIND". Returns:
    //   0    success (usbipd exit 0)
    //   >0   usbipd/service reported a failure exit code
    //   -1   service/pipe unavailable -> caller should fall back to runElevated()
    int callHelperService(const QString &op, const QString &busid);
    #endif

    QString m_usbip_binary;
};

#endif // USBIP_H
