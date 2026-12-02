#ifndef QVDCONNECTIONPARAMETERS_H
#define QVDCONNECTIONPARAMETERS_H
#include <QDebug>
#include <QMetaEnum>
#include <QObject>
#include <QSize>
#include <QString>

#include "qvdclient_global.h"
#include "usbip/usbdevice.h"
#include "usbip/usbdevicelist.h"

class LIBQVDCLIENT_EXPORT QVDConnectionParameters : public QObject {
    Q_OBJECT
   public:
    static constexpr quint16 DEFAULT_PORT = 8443;
    // SSL certificate options
    static constexpr const char *KEY_SSL_NO_CERT_CHECK = "ssl_no_cert_check";
    static constexpr const char *KEY_SSL_SAVE_CERT = "ssl_save_cert";
    bool sslNoCertCheck() const { return m_params.value(KEY_SSL_NO_CERT_CHECK, false).toBool(); }
    void setSslNoCertCheck(bool value) { m_params[KEY_SSL_NO_CERT_CHECK] = value; }
    bool sslSaveCert() const { return m_params.value(KEY_SSL_SAVE_CERT, false).toBool(); }
    void setSslSaveCert(bool value) { m_params[KEY_SSL_SAVE_CERT] = value; }

   public:
    enum ConnectionSpeed {
        Modem,
        ISDN,
        ADSL,
        WAN,
        LAN,
        Local
    };
    Q_ENUM(ConnectionSpeed)

    // Single source of truth for parsing the keyword form
    // (modem/isdn/adsl/wan/lan/local) shared by .ini, env var, CLI and URI
    // loading -- before this, ConfigLoader/EnvLoader parsed connection_speed
    // with a raw toInt() that silently mapped any non-numeric string (e.g.
    // "adsl" from a real .ini) to Modem (enum value 0) instead of erroring
    // or converting it correctly (qvd-client-qt#112 follow-up).
    // On failure (*ok == false, if ok is non-null), returns ADSL -- callers
    // must check *ok before using the return value; it is not a meaningful
    // fallback on its own.
    static ConnectionSpeed connectionSpeedFromString(const QString &str, bool *ok = nullptr);

    explicit QVDConnectionParameters(QObject *parent = nullptr);
    QVDConnectionParameters *clone(QObject *parent = nullptr) const;

    // Parameter metadata struct
    struct ParameterMeta {
        QString key;
        QString help;
        QVariant::Type type;
        QVariant defaultValue;
        QString envVar;
        QString cliName;
    };

    // Centralized parameter metadata
    static const QMap<QString, ParameterMeta> &parameterMeta();
    static QStringList allParameterKeys();

    // String keys for all parameters (for compatibility)
    static constexpr const char *KEY_HOST = "host";
    static constexpr const char *KEY_PORT = "port";
    static constexpr const char *KEY_USERNAME = "username";
    static constexpr const char *KEY_PASSWORD = "password";
    static constexpr const char *KEY_SECOND_FACTOR = "second_factor";
    static constexpr const char *KEY_TOKEN = "token";
    static constexpr const char *KEY_CONNECTION_SPEED = "connection_speed";
    static constexpr const char *KEY_GEOMETRY = "geometry";
    static constexpr const char *KEY_KEYBOARD = "keyboard";
    static constexpr const char *KEY_NXAGENT_EXTRA_ARGS = "nxagent_extra_args";
    static constexpr const char *KEY_NXPROXY_EXTRA_ARGS = "nxproxy_extra_args";
    static constexpr const char *KEY_XFREERDP_EXTRA_ARGS = "xfreerdp_extra_args";
    static constexpr const char *KEY_FULLSCREEN = "fullscreen";
    static constexpr const char *KEY_PRINTING = "printing";
    static constexpr const char *KEY_USB_FORWARDING = "usb_forwarding";
    // Mirrors client.usb.usbip.reattach_enable from the Perl client (QVD-Config-Core Defaults.pm)
    static constexpr const char *KEY_USB_REATTACH_ENABLE = "usb_reattach_enable";
    static constexpr const char *KEY_ENVIRONMENT_VARIABLES = "environment_variables";
    static constexpr const char *KEY_SHARED_FOLDERS = "shared_folders";
    static constexpr const char *KEY_SHARED_USB_DEVICES = "shared_usb_devices";
    // Raw sysfs style bus IDs (e.g. 3-6.1.3.1) for devices to share (no UI selection needed)
    static constexpr const char *KEY_SHARED_USB_BUSIDS = "shared_usb_busids";
    static constexpr const char *KEY_AUDIO = "audio";
    static constexpr const char *KEY_MICROPHONE = "microphone";
    static constexpr const char *KEY_AUDIO_COMPRESSION = "audio_compression";
    static constexpr const char *KEY_TIMEZONE = "timezone";
    static constexpr const char *KEY_VM_ID = "vm_id";
    static constexpr const char *KEY_VM_PROTOCOL = "vm_protocol";

    // Type-safe getters/setters (unchanged, but now use m_params)
    int vmId() const;
    void setVmId(int vmId);
    QString vmProtocol() const;
    void setVmProtocol(const QString &protocol);
    QString host() const;
    void setHost(const QString &host);
    quint16 port() const;
    void setPort(quint16 port);
    QString username() const;
    void setUsername(const QString &username);
    QString password() const;
    void setPassword(const QString &password);
    QString secondFactor() const;
    void setSecondFactor(const QString &second_factor);
    QString token() const;
    void setToken(const QString &token);
    ConnectionSpeed connectionSpeed() const;
    void setConnectionSpeed(const ConnectionSpeed &connectionSpeed);
    QSize geometry() const;
    void setGeometry(const QSize &geometry);
    QString keyboard() const;
    void setKeyboard(const QString &keyboard);
    QString nxagent_extra_args() const;
    void setNxagent_extra_args(const QString &nxagent_extra_args);
    QString nxproxy_extra_args() const;
    void setNxproxy_extra_args(const QString &nxproxy_extra_args);
    QString xfreerdp_extra_args() const;
    void setXfreerdp_extra_args(const QString &xfreerdp_extra_args);
    bool fullscreen() const;
    void setFullscreen(bool fullscreen);
    bool printing() const;
    void setPrinting(bool printing);
    bool usb_forwarding() const;
    void setUsb_forwarding(bool usb_forwarding);
    bool usbReattachEnable() const;
    void setUsbReattachEnable(bool usb_reattach_enable);
    QStringList environmentVariables() const;
    void setEnvironmentVariables(const QStringList &environment_variables);
    QStringList sharedFolders() const;
    void setSharedFolders(const QStringList &shared_folders);
    QList<USBDevice> sharedUsbDevices() const;
    void setSharedUsbDevices(const QList<USBDevice> &shared_usb_devices);
    QStringList sharedUsbBusids() const;  // robust parsing from string or stringlist
    void setSharedUsbBusids(const QStringList &ids) { m_params[KEY_SHARED_USB_BUSIDS] = ids; }
    bool audio() const;
    void setAudio(bool audio);
    bool microphone() const;
    void setMicrophone(bool microphone);
    bool audioCompression() const;
    void setAudioCompression(bool audioCompression);
    QString timezone() const;
    void setTimezone(const QString &new_timezone);

    QVariantMap toVariantMap() const;
    void fromVariantMap(const QVariantMap &map);

   private:
    QVariantMap m_params;
};

Q_DECLARE_METATYPE(QVDConnectionParameters::ConnectionSpeed)
Q_DECLARE_METATYPE(USBDevice)
Q_DECLARE_METATYPE(QList<USBDevice>)

LIBQVDCLIENT_EXPORT QDebug operator<<(QDebug debug, const QVDConnectionParameters &p);

#endif  // QVDCONNECTIONPARAMETERS_H
