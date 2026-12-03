#include "usbdevicelist.h"
#include <QString>
#include <QDebug>

#ifdef Q_OS_MACOS
#include <QCoreApplication>
#include <QPointer>
#include <thread>
#include "macos/qvdusbipdclient.h"
#include "macos/qvdusbservice.h"
#include "qvd_usbipd_protocol.h"

static bool macListDevices(QList<USBDevice> &devices, QString &error_out);
#endif

#ifdef Q_OS_WIN32
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonArray>
#include <QRegularExpression>
#include <QRegularExpressionMatch>

#include <iostream>
#include <windows.h>
#include <tchar.h>
#include <setupapi.h>
#include <initguid.h>
#include <cfgmgr32.h>
#include "helpers/pathtools.h"

DEFINE_GUID(GUID_DEVINTERFACE_USB_DEVICE, 0xA5DCBF10L, 0x6530, 0x11D2, 0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED);

// Best-effort enrichment via the PnP config manager: manufacturer, hardware
// ID and problem code (#31). Not available from `usbipd state` itself; the
// device may have already been removed/rebound by the time we look it up, in
// which case we just leave these fields at their defaults.
static void enrichFromDevNode(USBDevice &dev, const QString &instanceId)
{
    if (instanceId.isEmpty())
        return;

    DEVINST devInst = 0;
    if (CM_Locate_DevNodeW(&devInst, const_cast<DEVINSTID_W>(instanceId.toStdWString().c_str()),
                            CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) {
        qDebug() << "enrichFromDevNode: CM_Locate_DevNode failed for" << instanceId;
        return;
    }

    ULONG status = 0, problem = 0;
    if (CM_Get_DevNode_Status(&status, &problem, devInst, 0) == CR_SUCCESS) {
        dev.setProblemCode(static_cast<quint32>(problem));
    }

    wchar_t buf[512];
    ULONG len = sizeof(buf);
    if (CM_Get_DevNode_Registry_PropertyW(devInst, CM_DRP_MFG, nullptr, buf, &len, 0) == CR_SUCCESS) {
        dev.setManufacturer(QString::fromWCharArray(buf));
    }

    len = sizeof(buf);
    if (CM_Get_DevNode_Registry_PropertyW(devInst, CM_DRP_HARDWAREID, nullptr, buf, &len, 0) == CR_SUCCESS) {
        // REG_MULTI_SZ: take the first (most specific) entry.
        dev.setHardwareId(QString::fromWCharArray(buf));
    }
}
#endif


UsbDeviceList::~UsbDeviceList()
{
#ifdef Q_OS_WIN
    if ( m_usbip_process.state() == QProcess::Running ) {
        m_usbip_process.terminate();
        m_usbip_process.waitForFinished(500);
    }
#endif
}

QDir UsbDeviceList::getDevicePath() const
{
    return m_device_path;
}

void UsbDeviceList::setDevicePath(const QDir &device_path)
{
    m_device_path = device_path;
}

#if defined(Q_OS_WIN)
void UsbDeviceList::refreshBlocking() {
    // refresh() lanza "usbipd state" de forma asincrona; finished() (y con el, el parseo y updated()) se
    // emite dentro de waitForFinished().
    refresh();
    if (m_usbip_process.state() != QProcess::NotRunning && !m_usbip_process.waitForFinished(10000)) {
        qWarning() << "usbipd state did not finish in 10 s";
    }
}
#elif !defined(Q_OS_MACOS)
void UsbDeviceList::refreshBlocking() {
    refresh();
}
#endif

void UsbDeviceList::refresh() {
#ifdef Q_OS_MACOS
    if (m_mac_listing) {
        m_mac_list_again = true;  // one more pass when the current one ends
        return;
    }
#endif
    m_devices.clear();

#ifdef Q_OS_LINUX
    qInfo() << "Retrieving devices from " << m_device_path;

    UsbDatabase db;
    auto devices = m_device_path.entryList();

    for( auto& file : devices ) {
        qInfo() << "Creating device from " << file;
        USBDevice dev = USBDevice::fromPath(m_device_path.filePath(file), db);
        if ( dev.isValid() && dev.deviceClass() != USBDevice::Hub ) {
            m_devices.append(dev);
        }
    }

    qInfo() << "Device list done.";
    emit updated(true);
#endif
#ifdef Q_OS_MACOS
    // macOS (#141): the list comes from the qvd-usbipd service (root, it can
    // read every device) over XPC, in a worker thread: if launchd does not
    // start the service (it has to be approved again after some updates) the
    // call waits for its timeout, and the window must not wait with it.
    const auto status = QvdUsbService::status();
    if (status != QvdUsbService::Status::Enabled) {
        qInfo() << "USB service not enabled (" << QvdUsbService::statusName(status) << "): no USB device list";
        m_error.clear();
        emit updated(false);
        return;
    }
    m_mac_listing = true;
    QPointer<UsbDeviceList> self(this);
    std::thread([self]() {
        QList<USBDevice> devices;
        QString error;
        const bool ok = macListDevices(devices, error);
        // Back to the main thread; self is only dereferenced there
        if (QCoreApplication *app = QCoreApplication::instance()) {
            QMetaObject::invokeMethod(app, [self, ok, devices, error]() {
                if (self) {
                    self->macListFinished(ok, devices, error);
                }
            }, Qt::QueuedConnection);
        }
    }).detach();
#endif
#ifdef WIN32

    QString binary_path = PathTools::findBin("usbipd");
    if ( binary_path.isEmpty() ) {
       qCritical() << "Failed to find usbip binary";
       emit updated(false);
    } else {

       if (m_usbip_process.state() != QProcess::NotRunning) {
           qInfo() << "usbipd state already running";
           return;
       }
       // Una sola conexion aunque refresh() se llame varias veces (antes cada llamada anadia otra y el
       // parseo se repetia)
       QObject::connect(&m_usbip_process, &QProcess::started, this, &UsbDeviceList::processStarted, Qt::UniqueConnection);
       QObject::connect(&m_usbip_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,  &UsbDeviceList::processFinished, Qt::UniqueConnection);
       QObject::connect(&m_usbip_process, &QProcess::readyReadStandardError, this, &UsbDeviceList::processStderrReady, Qt::UniqueConnection);
       QObject::connect(&m_usbip_process, &QProcess::readyReadStandardOutput, this, &UsbDeviceList::processStdoutReady, Qt::UniqueConnection);

       m_usbip_output.clear();
       m_usbip_process.setProgram(binary_path);
       m_usbip_process.setArguments({"state"});
       m_usbip_process.start();
    }
#endif
}
#ifdef WIN32
void UsbDeviceList::processStarted()
{
	    qInfo() << "USBIP started";
}

void UsbDeviceList::processFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
	    qInfo() << "USBIP exited with code " << exitCode << ", status " << exitStatus;
	    m_usbip_output += m_usbip_process.readAllStandardOutput();
	    parseUsbipdState(m_usbip_output);
	    m_usbip_output.clear();
}

void UsbDeviceList::processStderrReady()
{
    if (!m_usbip_process.waitForStarted()) {
        qDebug() << "Failed to get usb devices!!";
        const QString error = m_usbip_process.readAllStandardError();

        if (!error.isEmpty()) {
            qDebug () << "Exit status: " << m_usbip_process.exitStatus() << ", Error: " << error;
        }
        return;
    }
}

void UsbDeviceList::processStdoutReady()
{
        // El JSON puede llegar en varios trozos: se parsea entero al terminar el proceso
        m_usbip_output += m_usbip_process.readAllStandardOutput();
}

void UsbDeviceList::parseUsbipdState(const QByteArray &data)
{
        qInfo() << "USBIP OUT: " << data;

        QJsonParseError jsonError;
        QJsonDocument document = QJsonDocument::fromJson( data, &jsonError );

        if( jsonError.error != QJsonParseError::NoError ) {
              qCritical() << "fromJson failed: " << jsonError.errorString() << Qt::endl;
              emit updated(false);
              return;
        }

        if( document.isObject() ) {
            QJsonObject jsonObj = document.object();
            const auto devices = jsonObj["Devices"];

            QString windev;
            QString busid;
            QString desc;
            QString instanceid;

            m_devices.clear();
            auto deviceArray = devices.toArray();

            for (const auto& device: deviceArray) {
                const auto obj = device.toObject();
                busid      = obj.value("BusId").toString();
                desc       = obj.value("Description").toString();
                instanceid = obj.value("InstanceId").toString();

                QUuid uuid;
                if (!obj.value("PersistedGuid").isUndefined()) {
                    uuid = QUuid::fromString(obj.value("PersistedGuid").toString());
                }

                USBDevice dev;

                // An example instanceId is:
                // USB\\VID_0951&PID_1643\\001CC0EC347CFC70671C2409
                //
                // We split this into parts:
                //  USB                        -- Discard
                //  VID_0951&PID_1643          -- USB Vendor and Product IDs
                //  001CC0EC347CFC70671C2409   -- Serial. May not be the actual serial number

                QStringList parts = instanceid.split("\\");
                if (busid.isEmpty() || parts.size() < 3) {
                    // Dispositivo recordado por usbipd pero no conectado (BusId null), o InstanceId raro
                    qInfo() << "Skipping usbipd entry without bus id or instance id:" << busid << instanceid;
                    continue;
                }
                parts.removeFirst(); // Remove the "USB" part, useless
                QString vidpid = parts.takeFirst();
                QString serial = parts.takeFirst();

                // Los ids son hexadecimales (VID_046D&PID_C52B); antes se leian como decimales y con
                // letras no casaban, asi que no coincidian con los vid:pid de la configuracion.
                static const QRegularExpression reIds("VID_([0-9A-Fa-f]{4})&PID_([0-9A-Fa-f]{4})");
                auto match = reIds.match(vidpid);
                if ( match.hasMatch() ) {
                    dev.setVendorId( match.captured(1).toInt(nullptr, 16) );
                    dev.setProductId( match.captured(2).toInt(nullptr, 16) );
                } else {
                    qWarning() << "Failed to parse VID/PID part: " << vidpid;
                }

                dev.setBusnum(busid);
                dev.setProduct(desc);
                dev.setInstanceId(instanceid);
                dev.setSerial(serial);

                enrichFromDevNode(dev, instanceid);

                m_devices.append(dev);
            }
        }

        qInfo() << "Device list done.";
        emit updated(true);
}

#endif

QList<USBDevice> UsbDeviceList::getDevices()
{
    return m_devices;
}

#ifdef Q_OS_MACOS
// Runs in a worker thread: only the USB service and local data, nothing of the UsbDeviceList.
static bool macListDevices(QList<USBDevice> &devices, QString &error_out) {
    // Hubs cannot be shared and are left out; what the service policy denies (HID boot keyboards/mice, network
    // adapters, internal devices, mounted storage) is kept but flagged.
    QList<QvdUsbipdClient::Device> found;
    QString error;
    bool listed;
    {
        QvdUsbipdClient client;
        listed = client.list(found, &error);
    }
    // "enabled" but unreachable: launchd does not start the service (EX_CONFIG, "needs LWCR update", seen after the
    // signature of the app changed). Nothing is done here: unregister + register did not fix it and, with a
    // Developer ID signature, threw away the user's approval (asked again on every USB replug). The window says so
    // and suggests restarting the Mac.
    if (!listed) {
        qWarning() << "Failed to get the USB device list from the USB service:" << error;
        error_out = error;
        return false;
    }
    for (const auto &d : found) {
        if (!d.exportable) {
            continue;
        }
        const int dash = d.busid.indexOf('-');
        USBDevice dev;
        dev.setBusnum(d.busid.left(dash));
        dev.setDevpath(d.busid.mid(dash + 1));
        dev.setVendorId(d.vid);
        dev.setProductId(d.pid);
        dev.setDeviceClass(static_cast<USBDevice::DeviceClass>(d.deviceClass));
        dev.setManufacturer(d.manufacturer);
        dev.setProduct(d.product.isEmpty() ? d.description : d.product);
        dev.setSerial(d.serial);
        dev.setHardwareId(QString::asprintf("%04x:%04x @ %s", d.vid, d.pid, qPrintable(d.busid)));
        if (!d.allowed) {
            if (d.reason == QLatin1String(QVD_USBIPD_REASON_HID_BOOT)) {
                dev.setDenyReason(USBDevice::DenyReason::KeyboardOrMouse);
            } else if (d.reason == QLatin1String(QVD_USBIPD_REASON_NETWORK)) {
                dev.setDenyReason(USBDevice::DenyReason::NetworkAdapter);
            } else if (d.reason == QLatin1String(QVD_USBIPD_REASON_INTERNAL)) {
                dev.setDenyReason(USBDevice::DenyReason::Internal);
            } else if (d.reason == QLatin1String(QVD_USBIPD_REASON_MOUNTED)) {
                dev.setDenyReason(USBDevice::DenyReason::MountedVolumes);
            } else {
                dev.setDenyReason(USBDevice::DenyReason::Other);
            }
        }
        devices.append(dev);
    }
    return true;
}

void UsbDeviceList::refreshBlocking() {
    QList<USBDevice> devices;
    QString error;
    const bool ok = QvdUsbService::status() == QvdUsbService::Status::Enabled && macListDevices(devices, error);
    m_devices = devices;
    m_error = error;
    if (!ok) {
        qWarning() << "USB device list (blocking) failed:" << error;
    }
}

void UsbDeviceList::macListFinished(bool ok, const QList<USBDevice> &devices, const QString &error) {
    m_mac_listing = false;
    m_devices = devices;
    m_error = error;
    if (ok) {
        qInfo() << "Device list done:" << m_devices.size() << "devices from the USB service";
    }
    emit updated(ok);
    if (m_mac_list_again) {
        m_mac_list_again = false;
        refresh();
    }
}
#endif
