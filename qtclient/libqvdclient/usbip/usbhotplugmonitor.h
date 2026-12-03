#ifndef USBHOTPLUGMONITOR_H
#define USBHOTPLUGMONITOR_H

#include <QMap>
#include <QObject>
#include <QPair>
#include <QSet>
#include <QString>

#include "qvdclient_global.h"

class QSocketNotifier;
class UsbDeviceList;
struct udev;
struct udev_monitor;
struct IONotificationPort;

/**
 * @brief Monitors USB hot-plug events (plug/unplug) via libudev.
 *
 * Emits deviceAdded()/deviceRemoved() for whole USB devices
 * (devtype "usb_device"; interfaces and hubs' sub-events are filtered out).
 *
 * Design notes (issue #38):
 *  - The netlink fd is drained in a loop on each activation: one
 *    QSocketNotifier activation can correspond to several queued uevents.
 *  - Only "add" and "remove" actions are propagated; "bind"/"unbind"/
 *    "change" are ignored (a shared device being rebound to usbip-host
 *    generates bind/unbind noise that must not be mistaken for hotplug).
 *  - A busid -> (vid, pid) map is kept, primed with the devices present
 *    when the monitor starts: on "remove" the device is gone from sysfs,
 *    so its identity can only come from this map.
 *  - "add" events are debounced (DEBOUNCE_MS) per busid: the kernel
 *    settles the device (driver probe, interfaces) in the instants after
 *    the add uevent, and sharing it too early can race that process.
 *
 * macOS (#141): IOKit notifications (IOUSBHostDevice first match /
 * terminated) on the main run loop; busid is derived from locationID the way
 * libusb/usbipdcpp do it ("<bus>-<port>[.<port>]*"). Capturing a device for
 * USB/IP (and handing it back) makes macOS re-enumerate it: a remove followed
 * by an add of the same busid within REENUM_GRACE_MS is taken as that and
 * ignored, so removals are reported REENUM_GRACE_MS late.
 *
 * Windows: CM_Register_Notification on GUID_DEVINTERFACE_USB_DEVICE (no
 * window needed; Windows 8+). The callback runs on a thread-pool thread and
 * only posts an event to this object; after DEBOUNCE_MS without more events
 * "usbipd state" is read again and compared with the previous list
 * (busid -> vid:pid), the same busids usbipd and the rest of the client use.
 * Binding a device to usbipd (driver swap) produces interface events too, but
 * the device keeps its busid and vid:pid in that list, so it is not reported.
 *
 * Implemented on Linux, macOS and Windows; start() returns false elsewhere.
 */
class LIBQVDCLIENT_EXPORT UsbHotplugMonitor : public QObject {
    Q_OBJECT
   public:
    static constexpr int DEBOUNCE_MS = 400;
    static constexpr int REENUM_GRACE_MS = 2000;  // macOS only

    explicit UsbHotplugMonitor(QObject *parent = nullptr);
    ~UsbHotplugMonitor() override;

    /** Starts monitoring. Returns false if unsupported or on error. */
    bool start();
    /** Stops monitoring and releases libudev resources. Idempotent. */
    void stop();
    bool isRunning() const;

   signals:
    /**
     * A USB device finished enumerating (debounced).
     * @param busid   sysfs bus id, e.g. "2-1"
     * @param vendorId  lowercase hex, e.g. "1050"
     * @param productId lowercase hex, e.g. "0402"
     */
    void deviceAdded(const QString &busid, const QString &vendorId, const QString &productId);

    /**
     * A USB device was unplugged.
     * vendorId/productId come from the internal map and may be empty if the
     * device was never seen by this monitor.
     */
    void deviceRemoved(const QString &busid, const QString &vendorId, const QString &productId);

   private slots:
    void udevDataAvailable();
#ifdef Q_OS_WIN
    void winDeviceEvent();
    void winListUpdated(bool ok);
#endif

   private:
    void primeKnownDevices();
    void scheduleAdd(const QString &busid);

    struct udev *m_udev = nullptr;
    struct udev_monitor *m_monitor = nullptr;
    QSocketNotifier *m_notifier = nullptr;

    // macOS (IOKit)
    static void ioDevicesAdded(void *refcon, unsigned int iterator);
    static void ioDevicesRemoved(void *refcon, unsigned int iterator);
    void drainAdded(unsigned int iterator, bool notify);
    void drainRemoved(unsigned int iterator, bool notify);
    IONotificationPort *m_io_port = nullptr;
    unsigned int m_io_added = 0;    // io_iterator_t
    unsigned int m_io_removed = 0;  // io_iterator_t
    QMap<quint64, QString> m_io_entries;  // registry entry id -> busid
    QSet<QString> m_pending_removes;

    // Windows (CM_Register_Notification + "usbipd state")
    void winRescan();
    void *m_cm_notify = nullptr;  // HCMNOTIFICATION
    UsbDeviceList *m_win_list = nullptr;
    bool m_win_debounce = false;      // a debounce timer is in flight
    bool m_win_listing = false;       // "usbipd state" is running
    bool m_win_rescan_again = false;  // events arrived while listing

    // busid -> (vid, pid) of currently present devices (for the remove case)
    QMap<QString, QPair<QString, QString>> m_known_devices;
    // busids with a debounce timer in flight
    QSet<QString> m_pending_adds;
};

#endif  // USBHOTPLUGMONITOR_H
