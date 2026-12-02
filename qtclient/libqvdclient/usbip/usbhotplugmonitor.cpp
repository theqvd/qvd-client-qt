#include "usbhotplugmonitor.h"

#include <QDebug>
#include <QSocketNotifier>
#include <QTimer>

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
    return m_notifier != nullptr;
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

#else  // !Q_OS_LINUX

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
