#ifdef _WIN32
// CM_Register_Notification y sus tipos solo se declaran para Windows 8 o posterior
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#endif
#include "usbhotplugmonitor.h"

#include <QDebug>
#include <QSocketNotifier>
#include <QTimer>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <cfgmgr32.h>
#include "usbdevicelist.h"
#endif

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <libudev.h>
#include <unistd.h>
#endif

UsbHotplugMonitor::UsbHotplugMonitor(QObject *parent) : QObject(parent) {
}

UsbHotplugMonitor::~UsbHotplugMonitor() {
    stop();
}

bool UsbHotplugMonitor::isRunning() const {
    return m_notifier != nullptr || m_io_port != nullptr || m_cm_notify != nullptr;
}

#ifdef Q_OS_LINUX

bool UsbHotplugMonitor::start() {
    if (isRunning()) return true;

    m_udev = udev_new();
    if (!m_udev) {
        qWarning() << "[UsbHotplugMonitor] udev_new() failed";
        return false;
    }

    // "udev" source: events after udev rule processing (device nodes and
    // properties are ready), as opposed to raw "kernel" events.
    m_monitor = udev_monitor_new_from_netlink(m_udev, "udev");
    if (!m_monitor) {
        qWarning() << "[UsbHotplugMonitor] udev_monitor_new_from_netlink() failed";
        stop();
        return false;
    }

    // Correction #2: only whole USB devices; interface add/remove and
    // driver bind/unbind sub-events are not hotplug.
    udev_monitor_filter_add_match_subsystem_devtype(m_monitor, "usb", "usb_device");

    if (udev_monitor_enable_receiving(m_monitor) < 0) {
        qWarning() << "[UsbHotplugMonitor] udev_monitor_enable_receiving() failed";
        stop();
        return false;
    }

    int fd = udev_monitor_get_fd(m_monitor);
    // Ensure non-blocking so the drain loop can terminate safely.
    int flags = fcntl(fd, F_GETFL);
    if (flags != -1) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    // Correction #3: prime the busid map with the devices already present,
    // so a later "remove" (sysfs already gone) can still be identified.
    primeKnownDevices();

    m_notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &UsbHotplugMonitor::udevDataAvailable);

    qInfo() << "[UsbHotplugMonitor] Started (fd" << fd << "," << m_known_devices.size() << "USB devices present)";
    return true;
}

void UsbHotplugMonitor::stop() {
    if (m_notifier) {
        m_notifier->setEnabled(false);
        delete m_notifier;
        m_notifier = nullptr;
    }
    if (m_monitor) {
        udev_monitor_unref(m_monitor);
        m_monitor = nullptr;
    }
    if (m_udev) {
        udev_unref(m_udev);
        m_udev = nullptr;
    }
    m_known_devices.clear();
    m_pending_adds.clear();
}

void UsbHotplugMonitor::primeKnownDevices() {
    struct udev_enumerate *en = udev_enumerate_new(m_udev);
    if (!en) return;
    udev_enumerate_add_match_subsystem(en, "usb");
    udev_enumerate_add_match_property(en, "DEVTYPE", "usb_device");
    udev_enumerate_scan_devices(en);

    struct udev_list_entry *entry;
    udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(en)) {
        const char *path = udev_list_entry_get_name(entry);
        struct udev_device *dev = udev_device_new_from_syspath(m_udev, path);
        if (!dev) continue;
        const char *busid = udev_device_get_sysname(dev);
        const char *vid = udev_device_get_sysattr_value(dev, "idVendor");
        const char *pid = udev_device_get_sysattr_value(dev, "idProduct");
        if (busid && vid && pid) {
            m_known_devices.insert(QString::fromLatin1(busid),
                                   qMakePair(QString::fromLatin1(vid), QString::fromLatin1(pid)));
        }
        udev_device_unref(dev);
    }
    udev_enumerate_unref(en);
}

void UsbHotplugMonitor::udevDataAvailable() {
    // Correction #1: one notifier activation may cover several queued
    // uevents; drain the fd until empty.
    while (true) {
        struct udev_device *dev = udev_monitor_receive_device(m_monitor);
        if (!dev) break;

        const char *action_c = udev_device_get_action(dev);
        const char *busid_c = udev_device_get_sysname(dev);
        QString action = action_c ? QString::fromLatin1(action_c) : QString();
        QString busid = busid_c ? QString::fromLatin1(busid_c) : QString();

        if (busid.isEmpty()) {
            udev_device_unref(dev);
            continue;
        }

        if (action == QLatin1String("add")) {
            const char *vid = udev_device_get_sysattr_value(dev, "idVendor");
            const char *pid = udev_device_get_sysattr_value(dev, "idProduct");
            if (vid && pid) {
                m_known_devices.insert(busid, qMakePair(QString::fromLatin1(vid), QString::fromLatin1(pid)));
            }
            qInfo() << "[UsbHotplugMonitor] add" << busid
                    << (vid ? vid : "?") << ":" << (pid ? pid : "?");
            scheduleAdd(busid);
        } else if (action == QLatin1String("remove")) {
            QPair<QString, QString> id = m_known_devices.take(busid);
            m_pending_adds.remove(busid);
            qInfo() << "[UsbHotplugMonitor] remove" << busid << id.first << ":" << id.second;
            emit deviceRemoved(busid, id.first, id.second);
        }
        // Other actions (bind/unbind/change) intentionally ignored.

        udev_device_unref(dev);
    }
}

void UsbHotplugMonitor::scheduleAdd(const QString &busid) {
    // Correction #4: debounce. Coalesce bursts for the same busid and give
    // the kernel time to finish enumerating before anyone rebinds it.
    if (m_pending_adds.contains(busid)) return;
    m_pending_adds.insert(busid);

    QTimer::singleShot(DEBOUNCE_MS, this, [this, busid]() {
        if (!m_pending_adds.remove(busid)) return;  // removed meanwhile
        auto it = m_known_devices.constFind(busid);
        if (it == m_known_devices.constEnd()) return;  // gone again
        emit deviceAdded(busid, it.value().first, it.value().second);
    });
}

#elif defined(Q_OS_MACOS)

namespace {

qint64 cfInt(io_service_t svc, CFStringRef key) {
    CFTypeRef ref = IORegistryEntryCreateCFProperty(svc, key, kCFAllocatorDefault, 0);
    qint64 v = -1;
    if (ref != nullptr) {
        if (CFGetTypeID(ref) != CFNumberGetTypeID() || !CFNumberGetValue((CFNumberRef)ref, kCFNumberSInt64Type, &v)) {
            v = -1;
        }
        CFRelease(ref);
    }
    return v;
}

// libusb (darwin): bus = byte alto del locationID, un nibble por nivel de puerto
QString busidFromLocation(quint32 loc) {
    QString busid = QString::number(loc >> 24) + QLatin1Char('-');
    for (int i = 0; i < 6; ++i) {
        const quint32 port = (loc >> (20 - 4 * i)) & 0x0f;
        if (port == 0) break;
        if (i > 0) busid += QLatin1Char('.');
        busid += QString::number(port);
    }
    return busid;
}

}  // namespace

bool UsbHotplugMonitor::start() {
    if (isRunning()) return true;
    m_io_port = IONotificationPortCreate(kIOMainPortDefault);
    if (m_io_port == nullptr) {
        qWarning() << "[UsbHotplugMonitor] IONotificationPortCreate() failed";
        return false;
    }
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(m_io_port), kCFRunLoopCommonModes);
    // Cada IOServiceMatching se consume en su llamada: uno por notificacion
    kern_return_t kr = IOServiceAddMatchingNotification(m_io_port, kIOFirstMatchNotification,
                                                        IOServiceMatching("IOUSBHostDevice"), ioDevicesAdded, this,
                                                        &m_io_added);
    if (kr == KERN_SUCCESS) {
        kr = IOServiceAddMatchingNotification(m_io_port, kIOTerminatedNotification,
                                              IOServiceMatching("IOUSBHostDevice"), ioDevicesRemoved, this,
                                              &m_io_removed);
    }
    if (kr != KERN_SUCCESS) {
        qWarning() << "[UsbHotplugMonitor] IOServiceAddMatchingNotification() failed:" << kr;
        stop();
        return false;
    }
    // Vaciar los iteradores los arma; los presentes son los conocidos al empezar
    drainAdded(m_io_added, false);
    drainRemoved(m_io_removed, false);
    qInfo() << "[UsbHotplugMonitor] Started (IOKit," << m_known_devices.size() << "USB devices present)";
    return true;
}

void UsbHotplugMonitor::stop() {
    if (m_io_added != 0) {
        IOObjectRelease(m_io_added);
        m_io_added = 0;
    }
    if (m_io_removed != 0) {
        IOObjectRelease(m_io_removed);
        m_io_removed = 0;
    }
    if (m_io_port != nullptr) {
        IONotificationPortDestroy(m_io_port);  // quita tambien su fuente del run loop
        m_io_port = nullptr;
    }
    m_known_devices.clear();
    m_pending_adds.clear();
    m_pending_removes.clear();
    m_io_entries.clear();
}

void UsbHotplugMonitor::ioDevicesAdded(void *refcon, unsigned int iterator) {
    static_cast<UsbHotplugMonitor *>(refcon)->drainAdded(iterator, true);
}

void UsbHotplugMonitor::ioDevicesRemoved(void *refcon, unsigned int iterator) {
    static_cast<UsbHotplugMonitor *>(refcon)->drainRemoved(iterator, true);
}

void UsbHotplugMonitor::drainAdded(unsigned int iterator, bool notify) {
    io_service_t svc;
    while ((svc = IOIteratorNext(iterator)) != 0) {
        const qint64 loc = cfInt(svc, CFSTR("locationID"));
        const qint64 vid = cfInt(svc, CFSTR("idVendor"));
        const qint64 pid = cfInt(svc, CFSTR("idProduct"));
        uint64_t entry = 0;
        IORegistryEntryGetRegistryEntryID(svc, &entry);
        IOObjectRelease(svc);
        if (loc < 0 || vid < 0 || pid < 0) continue;
        const QString busid = busidFromLocation(quint32(loc));
        const QString v = QString::asprintf("%04x", unsigned(vid));
        const QString p = QString::asprintf("%04x", unsigned(pid));
        m_io_entries.insert(entry, busid);
        m_known_devices.insert(busid, qMakePair(v, p));
        if (!notify) continue;
        if (m_pending_removes.remove(busid)) {
            // Lo ha capturado o devuelto el servicio USB (re-enumeracion), no es un enchufe nuevo
            qInfo() << "[UsbHotplugMonitor] re-enumerated" << busid << v << ":" << p << "(ignored)";
            continue;
        }
        qInfo() << "[UsbHotplugMonitor] add" << busid << v << ":" << p;
        scheduleAdd(busid);
    }
}

void UsbHotplugMonitor::drainRemoved(unsigned int iterator, bool notify) {
    io_service_t svc;
    while ((svc = IOIteratorNext(iterator)) != 0) {
        uint64_t entry = 0;
        IORegistryEntryGetRegistryEntryID(svc, &entry);
        IOObjectRelease(svc);
        const QString busid = m_io_entries.take(entry);
        if (!notify || busid.isEmpty()) continue;
        m_pending_adds.remove(busid);
        m_pending_removes.insert(busid);
        QTimer::singleShot(REENUM_GRACE_MS, this, [this, busid]() {
            if (!m_pending_removes.remove(busid)) return;  // volvio: re-enumeracion
            const QPair<QString, QString> id = m_known_devices.take(busid);
            qInfo() << "[UsbHotplugMonitor] remove" << busid << id.first << ":" << id.second;
            emit deviceRemoved(busid, id.first, id.second);
        });
    }
}

void UsbHotplugMonitor::udevDataAvailable() {
}

void UsbHotplugMonitor::primeKnownDevices() {
}

void UsbHotplugMonitor::scheduleAdd(const QString &busid) {
    if (m_pending_adds.contains(busid)) return;
    m_pending_adds.insert(busid);
    QTimer::singleShot(DEBOUNCE_MS, this, [this, busid]() {
        if (!m_pending_adds.remove(busid)) return;
        auto it = m_known_devices.constFind(busid);
        if (it == m_known_devices.constEnd()) return;
        emit deviceAdded(busid, it.value().first, it.value().second);
    });
}

#elif defined(Q_OS_WIN)

// GUID_DEVINTERFACE_USB_DEVICE (usbiodef.h): la interfaz que registra el driver de hub por cada dispositivo USB
static const GUID kUsbDeviceInterface = {0xA5DCBF10L, 0x6530, 0x11D2, {0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED}};

// Hilo del pool de Windows: solo se avisa al objeto en su hilo. CM_Unregister_Notification() espera a que
// terminen las llamadas en curso, y los eventos encolados para un objeto ya destruido se descartan.
static DWORD CALLBACK cmNotifyCallback(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action,
                                       PCM_NOTIFY_EVENT_DATA, DWORD) {
    if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) {
        QMetaObject::invokeMethod(static_cast<UsbHotplugMonitor *>(context), "winDeviceEvent", Qt::QueuedConnection);
    }
    return ERROR_SUCCESS;
}

static QMap<QString, QPair<QString, QString>> usbipdDevices(UsbDeviceList &list) {
    QMap<QString, QPair<QString, QString>> ret;
    for (const auto &dev : list.getDevices()) {
        if (dev.busnum().isEmpty()) continue;
        ret.insert(dev.busnum(), qMakePair(QString::asprintf("%04x", dev.vendorId() & 0xffff),
                                           QString::asprintf("%04x", dev.productId() & 0xffff)));
    }
    return ret;
}

bool UsbHotplugMonitor::start() {
    if (isRunning()) return true;

    // Dispositivos presentes al empezar: sin ellos un "remove" no sabria que vid:pid tenia
    UsbDeviceList initial;
    initial.refreshBlocking();
    m_known_devices = usbipdDevices(initial);

    CM_NOTIFY_FILTER filter = {};
    filter.cbSize = sizeof(filter);
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    filter.u.DeviceInterface.ClassGuid = kUsbDeviceInterface;
    HCMNOTIFICATION handle = nullptr;
    const CONFIGRET cr = CM_Register_Notification(&filter, this, cmNotifyCallback, &handle);
    if (cr != CR_SUCCESS) {
        qWarning() << "[UsbHotplugMonitor] CM_Register_Notification failed, CONFIGRET" << cr;
        m_known_devices.clear();
        return false;
    }
    m_cm_notify = handle;

    m_win_list = new UsbDeviceList();
    m_win_list->setParent(this);
    connect(m_win_list, &UsbDeviceList::updated, this, &UsbHotplugMonitor::winListUpdated);

    qInfo() << "[UsbHotplugMonitor] Monitoring USB devices (CM_Register_Notification); present:"
            << m_known_devices.keys();
    return true;
}

void UsbHotplugMonitor::stop() {
    if (m_cm_notify) {
        CM_Unregister_Notification(static_cast<HCMNOTIFICATION>(m_cm_notify));
        m_cm_notify = nullptr;
    }
    delete m_win_list;
    m_win_list = nullptr;
    m_win_debounce = m_win_listing = m_win_rescan_again = false;
    m_known_devices.clear();
}

void UsbHotplugMonitor::winDeviceEvent() {
    if (!m_cm_notify || m_win_debounce) return;
    // Varias interfaces llegan seguidas (y el dispositivo tarda en asentarse): se lee la lista una vez,
    // DEBOUNCE_MS despues del primer evento
    m_win_debounce = true;
    QTimer::singleShot(DEBOUNCE_MS, this, [this]() {
        m_win_debounce = false;
        winRescan();
    });
}

void UsbHotplugMonitor::winRescan() {
    if (!m_win_list) return;
    if (m_win_listing) {
        m_win_rescan_again = true;
        return;
    }
    m_win_listing = true;
    m_win_list->refresh();
}

void UsbHotplugMonitor::winListUpdated(bool ok) {
    m_win_listing = false;
    if (ok && m_win_list) {
        const auto current = usbipdDevices(*m_win_list);
        const auto previous = m_known_devices;
        m_known_devices = current;
        // Un busid con otro vid:pid es otro dispositivo en ese puerto: se quita el anterior y se anade el nuevo
        for (auto it = previous.constBegin(); it != previous.constEnd(); ++it) {
            if (current.value(it.key()) != it.value()) {
                qInfo() << "[UsbHotplugMonitor] removed" << it.key() << it.value().first << it.value().second;
                emit deviceRemoved(it.key(), it.value().first, it.value().second);
            }
        }
        for (auto it = current.constBegin(); it != current.constEnd(); ++it) {
            if (previous.value(it.key()) != it.value()) {
                qInfo() << "[UsbHotplugMonitor] added" << it.key() << it.value().first << it.value().second;
                emit deviceAdded(it.key(), it.value().first, it.value().second);
            }
        }
    } else {
        qWarning() << "[UsbHotplugMonitor] usbipd state failed; keeping the previous device list";
    }
    if (m_win_rescan_again) {
        m_win_rescan_again = false;
        winRescan();
    }
}

void UsbHotplugMonitor::udevDataAvailable() {
}

void UsbHotplugMonitor::primeKnownDevices() {
}

void UsbHotplugMonitor::scheduleAdd(const QString &busid) {
    Q_UNUSED(busid)
}

#else  // !Q_OS_LINUX && !Q_OS_MACOS && !Q_OS_WIN

bool UsbHotplugMonitor::start() {
    qInfo() << "[UsbHotplugMonitor] Not supported on this platform";
    return false;
}

void UsbHotplugMonitor::stop() {
}

void UsbHotplugMonitor::udevDataAvailable() {
}

void UsbHotplugMonitor::primeKnownDevices() {
}

void UsbHotplugMonitor::scheduleAdd(const QString &busid) {
    Q_UNUSED(busid)
}

#endif
