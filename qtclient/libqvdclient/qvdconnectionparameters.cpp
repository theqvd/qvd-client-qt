#include "qvdconnectionparameters.h"

#include <QDebug>
#include <QMap>
#include <QMetaType>
#include <QSize>
#include <QStringList>
#include <QVariant>

#include "usbip/usbdevice.h"

// Auxiliary function to generate env var name from key
// Example: envVarName("ssl_no_cert_check") -> "QVD_SSL_NO_CERT_CHECK"
static QString envVarName(const QString &key) {
    return QString("QVD_%1").arg(key.toUpper().replace('-', '_'));
}

// Auxiliary function to generate CLI name from key
// Example: cliName("ssl_no_cert_check") -> "ssl-no-cert-check"
static QString cliName(const QString &key) {
    QString name = key;
    if (name.startsWith("KEY_"))
        name = name.mid(4);
    return name.toLower().replace('_', '-');
}

// Helper to generate a pair (key, ParameterMeta)
// Example: genParameterMeta("ssl_no_cert_check", QVariant::Bool, false, "desc")
//   -> ("ssl_no_cert_check", ParameterMeta{...})
static QPair<QString, QVDConnectionParameters::ParameterMeta> genParameterMeta(const QString &key, QVariant::Type type, QVariant defaultValue, const QString &desc) {
    return qMakePair(key, QVDConnectionParameters::ParameterMeta{
                              key,
                              desc,
                              type,
                              defaultValue,
                              envVarName(key),
                              cliName(key)});
}

// Static parameter metadata
const QMap<QString, QVDConnectionParameters::ParameterMeta> &QVDConnectionParameters::parameterMeta() {
    static QMap<QString, ParameterMeta> meta;
    if (meta.isEmpty()) {
        const QPair<QString, ParameterMeta> params[] = {
            genParameterMeta(KEY_SSL_NO_CERT_CHECK, QVariant::Bool, false, "Disable SSL certificate verification for testing. Use only for development. For permanent acceptance, see ssl-save-cert."),
            genParameterMeta(KEY_SSL_SAVE_CERT, QVariant::Bool, false, "Accept and save the incoming SSL certificate to the .ini file for future connections."),
            genParameterMeta(KEY_HOST, QVariant::String, QString(), "Server host to connect to"),
            genParameterMeta(KEY_PORT, QVariant::UInt, QVDConnectionParameters::DEFAULT_PORT, "Server port"),
            genParameterMeta(KEY_USERNAME, QVariant::String, QString(), "Login username"),
            genParameterMeta(KEY_PASSWORD, QVariant::String, QString(), "Login password"),
            genParameterMeta(KEY_SECOND_FACTOR, QVariant::String, QString(), "Second factor for authentication"),
            genParameterMeta(KEY_TOKEN, QVariant::String, QString(), "Bearer token for authentication"),
            genParameterMeta(KEY_CONNECTION_SPEED, QVariant::Int, QVDConnectionParameters::ADSL, "Connection speed (modem, isdn, adsl, wan, lan, local)"),
            genParameterMeta(KEY_GEOMETRY, QVariant::Size, QSize(1024, 768), "Window geometry (e.g. 1024x768)"),
            genParameterMeta(KEY_KEYBOARD, QVariant::String, QString("empty/empty"), "Keyboard layout"),
            genParameterMeta(KEY_NXAGENT_EXTRA_ARGS, QVariant::String, QString(), "Extra arguments for nxagent"),
            genParameterMeta(KEY_NXPROXY_EXTRA_ARGS, QVariant::String, QString(), "Extra arguments for nxproxy"),
            genParameterMeta(KEY_XFREERDP_EXTRA_ARGS, QVariant::String, QString(), "Extra arguments for xfreerdp"),
            genParameterMeta(KEY_FULLSCREEN, QVariant::Bool, false, "Fullscreen mode"),
            genParameterMeta(KEY_PRINTING, QVariant::Bool, false, "Enable printing"),
            genParameterMeta(KEY_USB_FORWARDING, QVariant::Bool, false, "Enable USB forwarding"),
            genParameterMeta(KEY_USB_REATTACH_ENABLE, QVariant::Bool, false,
                             "Automatically re-share a shared USB device when it is physically unplugged and plugged back in during a session (requires usb_forwarding)"),
            genParameterMeta(KEY_ENVIRONMENT_VARIABLES, QVariant::StringList, QStringList(), "Environment variables"),
            genParameterMeta(KEY_SHARED_FOLDERS, QVariant::StringList, QStringList(), "Shared folders"),
            genParameterMeta(KEY_SHARED_USB_DEVICES, QVariant::List, QVariantList(), "Shared USB devices (format: vvvv:pppp[@serial]); repeat or comma-separate. Example: --shared-usb-devices 047f:c056 --shared-usb-devices 27c6:633c@UID123"),
            genParameterMeta(KEY_SHARED_USB_BUSIDS, QVariant::StringList, QStringList(), "Raw sysfs USB bus IDs to share (e.g. 3-6.1.3.1). Not shown in UI. Accepts list, repeat, env var (QVD_SHARED_USB_BUSIDS)."),
            genParameterMeta(KEY_AUDIO, QVariant::Bool, false, "Enable audio"),
            genParameterMeta(KEY_MICROPHONE, QVariant::Bool, false, "Enable microphone"),
            genParameterMeta(KEY_AUDIO_COMPRESSION, QVariant::Bool, true, "Enable audio compression"),

            genParameterMeta(KEY_TIMEZONE, QVariant::String, QString(), "Timezone"),
            genParameterMeta(KEY_VM_ID, QVariant::Int, -1, "Indicates the vm_id of the connection, usually used with the --connect-to-vm option."),
            genParameterMeta(KEY_VM_PROTOCOL, QVariant::String, QStringLiteral("nx"), "VM protocol to use for connection (nx or rdp), default is nx.")};
        for (const auto &p : params) {
            meta.insert(p.first, p.second);
        }
    }
    return meta;
}

QStringList QVDConnectionParameters::allParameterKeys() {
    return parameterMeta().keys();
}

QVDConnectionParameters::ConnectionSpeed QVDConnectionParameters::connectionSpeedFromString(const QString &str, bool *ok) {
    QString s = str.toLower().trimmed();
    if (ok) *ok = true;
    if (s == "modem") return Modem;
    if (s == "isdn") return ISDN;
    if (s == "adsl") return ADSL;
    if (s == "wan") return WAN;
    if (s == "lan") return LAN;
    if (s == "local") return Local;
    if (ok) *ok = false;
    return ADSL;
}

QVDConnectionParameters *QVDConnectionParameters::clone(QObject *parent) const {
    QVDConnectionParameters *copy = new QVDConnectionParameters(parent);
    copy->fromVariantMap(this->toVariantMap());
    return copy;
}

QVDConnectionParameters::QVDConnectionParameters(QObject *parent)
    : QObject(parent) {
    qRegisterMetaType<QList<USBDevice>>("QList<USBDevice>");
    qRegisterMetaType<USBDevice>("USBDevice");
}

// Type-safe getters/setters
QString QVDConnectionParameters::host() const { return m_params.value(KEY_HOST).toString(); }
void QVDConnectionParameters::setHost(const QString &host) { m_params[KEY_HOST] = host; }
quint16 QVDConnectionParameters::port() const { return m_params.value(KEY_PORT, DEFAULT_PORT).toUInt(); }
void QVDConnectionParameters::setPort(quint16 port) { m_params[KEY_PORT] = port; }
QString QVDConnectionParameters::username() const { return m_params.value(KEY_USERNAME).toString(); }
void QVDConnectionParameters::setUsername(const QString &username) { m_params[KEY_USERNAME] = username; }
QString QVDConnectionParameters::password() const { return m_params.value(KEY_PASSWORD).toString(); }
void QVDConnectionParameters::setPassword(const QString &password) { m_params[KEY_PASSWORD] = password; }
QString QVDConnectionParameters::secondFactor() const { return m_params.value(KEY_SECOND_FACTOR).toString(); }
void QVDConnectionParameters::setSecondFactor(const QString &second_factor) { m_params[KEY_SECOND_FACTOR] = second_factor; }
QString QVDConnectionParameters::token() const { return m_params.value(KEY_TOKEN).toString(); }
void QVDConnectionParameters::setToken(const QString &token) { m_params[KEY_TOKEN] = token; }
QVDConnectionParameters::ConnectionSpeed QVDConnectionParameters::connectionSpeed() const { return static_cast<ConnectionSpeed>(m_params.value(KEY_CONNECTION_SPEED, ADSL).toInt()); }
void QVDConnectionParameters::setConnectionSpeed(const ConnectionSpeed &connectionSpeed) { m_params[KEY_CONNECTION_SPEED] = static_cast<int>(connectionSpeed); }
QSize QVDConnectionParameters::geometry() const { return m_params.value(KEY_GEOMETRY, QSize(1024, 768)).toSize(); }
void QVDConnectionParameters::setGeometry(const QSize &geometry) { m_params[KEY_GEOMETRY] = geometry; }
QString QVDConnectionParameters::keyboard() const { return m_params.value(KEY_KEYBOARD, "empty/empty").toString(); }
void QVDConnectionParameters::setKeyboard(const QString &keyboard) { m_params[KEY_KEYBOARD] = keyboard; }
QString QVDConnectionParameters::nxagent_extra_args() const { return m_params.value(KEY_NXAGENT_EXTRA_ARGS).toString(); }
void QVDConnectionParameters::setNxagent_extra_args(const QString &nxagent_extra_args) { m_params[KEY_NXAGENT_EXTRA_ARGS] = nxagent_extra_args; }
QString QVDConnectionParameters::nxproxy_extra_args() const { return m_params.value(KEY_NXPROXY_EXTRA_ARGS).toString(); }
void QVDConnectionParameters::setNxproxy_extra_args(const QString &nxproxy_extra_args) { m_params[KEY_NXPROXY_EXTRA_ARGS] = nxproxy_extra_args; }
QString QVDConnectionParameters::xfreerdp_extra_args() const { return m_params.value(KEY_XFREERDP_EXTRA_ARGS).toString(); }
void QVDConnectionParameters::setXfreerdp_extra_args(const QString &xfreerdp_extra_args) { m_params[KEY_XFREERDP_EXTRA_ARGS] = xfreerdp_extra_args; }
bool QVDConnectionParameters::fullscreen() const { return m_params.value(KEY_FULLSCREEN, false).toBool(); }
void QVDConnectionParameters::setFullscreen(bool fullscreen) { m_params[KEY_FULLSCREEN] = fullscreen; }
bool QVDConnectionParameters::printing() const { return m_params.value(KEY_PRINTING, false).toBool(); }
void QVDConnectionParameters::setPrinting(bool printing) { m_params[KEY_PRINTING] = printing; }
bool QVDConnectionParameters::usb_forwarding() const { return m_params.value(KEY_USB_FORWARDING, false).toBool(); }
void QVDConnectionParameters::setUsb_forwarding(bool usb_forwarding) { m_params[KEY_USB_FORWARDING] = usb_forwarding; }
bool QVDConnectionParameters::usbReattachEnable() const { return m_params.value(KEY_USB_REATTACH_ENABLE, false).toBool(); }
void QVDConnectionParameters::setUsbReattachEnable(bool usb_reattach_enable) { m_params[KEY_USB_REATTACH_ENABLE] = usb_reattach_enable; }
QStringList QVDConnectionParameters::environmentVariables() const { return m_params.value(KEY_ENVIRONMENT_VARIABLES).toStringList(); }
void QVDConnectionParameters::setEnvironmentVariables(const QStringList &environment_variables) { m_params[KEY_ENVIRONMENT_VARIABLES] = environment_variables; }
QStringList QVDConnectionParameters::sharedFolders() const { return m_params.value(KEY_SHARED_FOLDERS).toStringList(); }
void QVDConnectionParameters::setSharedFolders(const QStringList &shared_folders) { m_params[KEY_SHARED_FOLDERS] = shared_folders; }
QList<USBDevice> QVDConnectionParameters::sharedUsbDevices() const { return m_params.value(KEY_SHARED_USB_DEVICES).value<QList<USBDevice>>(); }
void QVDConnectionParameters::setSharedUsbDevices(const QList<USBDevice> &shared_usb_devices) { m_params[KEY_SHARED_USB_DEVICES] = QVariant::fromValue(shared_usb_devices); }
QStringList QVDConnectionParameters::sharedUsbBusids() const {
    QVariant v = m_params.value(KEY_SHARED_USB_BUSIDS);
    QStringList out;
    if (!v.isValid()) return out;
    if (v.type() == QVariant::StringList) {
        out = v.toStringList();
    } else if (v.type() == QVariant::List) {
        for (const QVariant &item : v.toList()) out << item.toString();
    } else {
        QString raw = v.toString();
        if (!raw.isEmpty()) {
            QString norm = raw;
            norm.replace(QRegExp("[\n\r\t; ]+"), ",");
            const QStringList parts = norm.split(',', Qt::SkipEmptyParts);
            for (QString p : parts) {
                p = p.trimmed();
                if (p.isEmpty()) continue;
                if (!out.contains(p)) out << p;
            }
        }
    }
    return out;
}
bool QVDConnectionParameters::audio() const { return m_params.value(KEY_AUDIO, false).toBool(); }
void QVDConnectionParameters::setAudio(bool audio) { m_params[KEY_AUDIO] = audio; }
bool QVDConnectionParameters::microphone() const { return m_params.value(KEY_MICROPHONE, false).toBool(); }
void QVDConnectionParameters::setMicrophone(bool microphone) { m_params[KEY_MICROPHONE] = microphone; }
bool QVDConnectionParameters::audioCompression() const { return m_params.value(KEY_AUDIO_COMPRESSION, true).toBool(); }
void QVDConnectionParameters::setAudioCompression(bool audioCompression) { m_params[KEY_AUDIO_COMPRESSION] = audioCompression; }
QString QVDConnectionParameters::timezone() const { return m_params.value(KEY_TIMEZONE).toString(); }
void QVDConnectionParameters::setTimezone(const QString &new_timezone) { m_params[KEY_TIMEZONE] = new_timezone; }
int QVDConnectionParameters::vmId() const { return m_params.value(KEY_VM_ID, -1).toInt(); }
void QVDConnectionParameters::setVmId(int vmId) { m_params[KEY_VM_ID] = vmId; }
QString QVDConnectionParameters::vmProtocol() const { return m_params.value(KEY_VM_PROTOCOL, QStringLiteral("nx")).toString(); }
void QVDConnectionParameters::setVmProtocol(const QString &protocol) { m_params[KEY_VM_PROTOCOL] = protocol; }

QVariantMap QVDConnectionParameters::toVariantMap() const { return m_params; }
void QVDConnectionParameters::fromVariantMap(const QVariantMap &map) {
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        if (it.key() == KEY_CONNECTION_SPEED && it.value().type() == QVariant::String) {
            // qvdclient:// URIs (QvdClientUriParser) pass connection_speed
            // as the raw keyword string from the query string -- storing
            // it as-is left the same silent toInt()-to-Modem bug this diff
            // fixes for .ini/env/CLI (qvd-client-qt#113 follow-up: the URI
            // is the 4th entry point and was missed in the first pass).
            bool ok = false;
            auto speed = connectionSpeedFromString(it.value().toString(), &ok);
            if (ok) {
                m_params[it.key()] = static_cast<int>(speed);
            } else {
                qWarning() << "Invalid connection_speed value:" << it.value() << "-- keeping default";
            }
            continue;
        }
        m_params[it.key()] = it.value();
    }
}

QDebug operator<<(QDebug debug, const QVDConnectionParameters &p) {
    QDebugStateSaver saver(debug);
    debug.nospace() << "QVDConnectionParameters{";
    const QVariantMap map = p.toVariantMap();
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        debug.nospace() << " " << it.key() << " = ";
        if (it.key() == QVDConnectionParameters::KEY_PASSWORD || it.key() == QVDConnectionParameters::KEY_SECOND_FACTOR
            || it.key() == QVDConnectionParameters::KEY_TOKEN) {
            debug.nospace() << "********";
        } else {
            debug.nospace() << it.value();
        }
        if (std::next(it) != map.cend())
            debug.nospace() << ";";
    }
    debug.nospace() << " }";
    return debug;
}
