#ifndef USBDEVICE_H
#define USBDEVICE_H

#include <QDebug>
#include <QDir>
#include <QObject>
#include <QUuid>

#include "qvdclient_global.h"
#include "usbdatabase.h"

class LIBQVDCLIENT_EXPORT USBDevice {
   public:
    // from https://www.usb.org/defined-class-codes
    typedef enum {
        UseDescriptor = 0x00,
        Audio = 0x01,
        Communications = 0x02,
        HID = 0x03,
        Physical = 0x05,
        Image = 0x06,
        Printer = 0x07,
        MassStorage = 0x08,
        Hub = 0x09,
        CDC_Data = 0x0a,
        SmartCard = 0x0b,
        ContentSecurity = 0x0d,
        Video = 0x0e,
        PersonalHealthcare = 0x0f,
        AudioVideo = 0x10,
        Billboard = 0x11,
        USBCBridge = 0x12,
        Diagnostic = 0xDC,
        Wireless = 0xE0,
        Miscellaneous = 0xEF,
        ApplicationSpecific = 0xFE,
        VendorSpecific = 0xFF
    } DeviceClass;

    USBDevice();

    static USBDevice fromPath(const QString &path, const UsbDatabase &db) {
        return fromPath(QDir(path), db);
    }

    static USBDevice fromPath(const QDir &path, const UsbDatabase &db);

    int vendorId() const;
    void setVendorId(int vendor_id);

    int productId() const;
    void setProductId(int product_id);

    QString manufacturer() const;
    void setManufacturer(const QString &manufacturer);

    QString serial() const;
    void setSerial(const QString &serial);

    DeviceClass deviceClass() const;
    void setDeviceClass(DeviceClass device_class);

    QString product() const;
    void setProduct(const QString &product);

    bool isValid() const {
        return m_product_id != 0 && m_vendor_id != 0;
    }

    QString getDeviceId() const;

    /**
     * Serialize this device into a compact stable string form: "vvvv:pppp[@serial]"
     * where vvvv and pppp are lowercase hex zero-padded to 4 chars.
     */
    QString serialize() const;

    /**
     * Deserialize a device from the compact string form produced by serialize().
     * Returns a USBDevice with vendor/product (and optional serial) filled in; it may be invalid if parsing fails.
     */
    static USBDevice deserialize(const QString &str);

    bool operator==(const USBDevice &other) const;

    QString busnum() const;
    void setBusnum(const QString &busnum);

    QString devpath() const;
    void setDevpath(const QString &devpath);

    QString fullDevPath() const {
#ifdef Q_OS_WIN
        // No devpath() on win32
        return busnum();
#else
        return QString("%1-%2").arg(busnum()).arg(devpath());
#endif
    }

    /**
     * @brief instanceId
     * @note Windows only
     * @return
     */
    QString instanceId() const { return m_instance_id; }

    /**
     * @brief setInstanceId
     * @note Windows only
     * @param id
     */
    void setInstanceId(const QString &id) { m_instance_id = id; }

    /**
     * @brief persistedGuid
     * @note Windows only
     * @return
     */
    QUuid persistedGuid() const { return m_persisted_guid; }

    /**
     * @brief setPersistedGuid
     * @note Windows only
     * @param uuid
     */
    void setPersistedGuid(const QUuid &uuid) { m_persisted_guid = uuid; }

    /**
     * @brief hardwareId
     * @note Windows only. Raw Windows Hardware ID (e.g. "USB\\VID_1050&PID_0402&REV_0521").
     * @return
     */
    QString hardwareId() const { return m_hardware_id; }

    /**
     * @brief setHardwareId
     * @note Windows only
     * @param id
     */
    void setHardwareId(const QString &id) { m_hardware_id = id; }

    /**
     * @brief problemCode
     * @note Windows only. CM_PROB_* code from CM_Get_DevNode_Status(), 0 = no problem.
     * @return
     */
    quint32 problemCode() const { return m_problem_code; }

    /**
     * @brief setProblemCode
     * @note Windows only
     * @param code
     */
    void setProblemCode(quint32 code) { m_problem_code = code; }

    /// Why the USB service refuses to share the device (macOS: policy of qvd-usbipd). None: it can be shared.
    enum class DenyReason { None, KeyboardOrMouse, NetworkAdapter, Internal, MountedVolumes, Other };

    /**
     * @brief denyReason
     * @note macOS only. The qvd-usbipd service policy denies sharing it (the GUI disables its checkbox).
     */
    DenyReason denyReason() const { return m_deny_reason; }
    void setDenyReason(DenyReason r) { m_deny_reason = r; }
    bool denied() const { return m_deny_reason != DenyReason::None; }

   private:
    QString m_manufacturer;
    QString m_product;
    int m_vendor_id = 0;
    int m_product_id = 0;
    DeviceClass m_device_class = UseDescriptor;
    QString m_serial;
    QString m_instance_id;
    QUuid m_persisted_guid;
    QString m_hardware_id;
    quint32 m_problem_code = 0;
    DenyReason m_deny_reason = DenyReason::None;

    QString m_busnum;
    QString m_devpath;
};

LIBQVDCLIENT_EXPORT QDebug operator<<(QDebug debug, const USBDevice &p);

#endif  // USBDEVICE_H
