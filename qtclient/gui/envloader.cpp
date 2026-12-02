#include "envloader.h"

#include <QDebug>
#include <QSize>
#include <QVariant>

void EnvLoader::loadEnv(QVDConnectionParameters *params) {
    if (!params) return;
    const auto &metaMap = QVDConnectionParameters::parameterMeta();
    for (const auto &meta : metaMap) {
        if (meta.envVar.isEmpty()) continue;
        QByteArray envValue = qgetenv(meta.envVar.toUtf8().constData());
        if (envValue.isEmpty()) continue;

        // Special handling for connection speed: QVD_CONNECTION_SPEED takes
        // the keyword form (modem/isdn/adsl/wan/lan/local), like .ini and
        // CLI -- the generic QVariant::Int branch below would try toInt()
        // on it and silently fail (qvd-client-qt#112 follow-up).
        if (meta.key == QVDConnectionParameters::KEY_CONNECTION_SPEED) {
            bool ok = false;
            auto speed = QVDConnectionParameters::connectionSpeedFromString(QString::fromUtf8(envValue), &ok);
            if (ok) {
                params->setConnectionSpeed(speed);
            } else {
                qWarning() << "Invalid" << meta.envVar << "value:" << envValue << "-- keeping default";
            }
            continue;
        }
        // Special handling for shared USB devices: QVD_SHARED_USB_DEVICES
        // Format: comma or whitespace separated list of serialized USB devices
        // using the same syntax as USBDevice::serialize(): vvvv:pppp[@serial]
        // Examples:
        //   QVD_SHARED_USB_DEVICES=047f:c056
        //   QVD_SHARED_USB_DEVICES=047f:c056,27c6:633c@ABC123
        //   QVD_SHARED_USB_DEVICES="047f:c056 27c6:633c"
        if (meta.key == QVDConnectionParameters::KEY_SHARED_USB_DEVICES) {
            QString raw = QString::fromUtf8(envValue).trimmed();
            if (!raw.isEmpty()) {
                // Normalize separators: whitespace / semicolons -> commas
                raw.replace(QRegExp("[\\s;]+"), ",");
                QStringList specs = raw.split(',', Qt::SkipEmptyParts);
                QList<USBDevice> devices;
                for (QString spec : specs) {
                    spec = spec.trimmed();
                    if (spec.isEmpty()) continue;
                    USBDevice dev = USBDevice::deserialize(spec.toLower());
                    if (!dev.isValid()) {
                        qWarning() << "Ignoring invalid USB device spec from env" << meta.envVar << ":" << spec;
                        continue;
                    }
                    devices.append(dev);
                }
                if (!devices.isEmpty()) {
                    params->setSharedUsbDevices(devices);
                }
            }
            continue;  // handled; skip generic switch
        }
        if (meta.key == QVDConnectionParameters::KEY_SHARED_USB_BUSIDS) {
            QString raw = QString::fromUtf8(envValue).trimmed();
            if (!raw.isEmpty()) {
                raw.replace(QRegExp("[\\s;]+"), ",");
                QStringList parts = raw.split(',', Qt::SkipEmptyParts);
                QStringList cleaned;
                for (QString p : parts) {
                    p = p.trimmed();
                    if (p.isEmpty()) continue;
                    if (!QRegExp("^[0-9][0-9A-Za-z:.-]*$").exactMatch(p)) {
                        qWarning() << "Ignoring invalid USB busid from env" << meta.envVar << ":" << p;
                        continue;
                    }
                    if (!cleaned.contains(p)) cleaned << p;
                }
                if (!cleaned.isEmpty()) params->setSharedUsbBusids(cleaned);
            }
            continue;  // handled
        }
        QVariant value;
        bool meaningful = false;
        switch (meta.type) {
            case QVariant::Bool:
                value = (envValue == "1" || envValue.toLower() == "true");
                meaningful = true;  // always meaningful for bool
                break;
            case QVariant::Int:
            case QVariant::UInt: {
                bool ok = false;
                int v = QString::fromUtf8(envValue).toInt(&ok);
                if (ok) {
                    value = v;
                    meaningful = true;
                }
                break;
            }
            case QVariant::String: {
                QString str = QString::fromUtf8(envValue);
                if (!str.isEmpty() && str != "@Invalid()") {
                    value = str;
                    meaningful = true;
                }
                break;
            }
            case QVariant::StringList: {
                QStringList list = QString::fromUtf8(envValue).split(":", Qt::SkipEmptyParts);
                if (!list.isEmpty()) {
                    value = list;
                    meaningful = true;
                }
                break;
            }
            case QVariant::Size: {
                QStringList parts = QString::fromUtf8(envValue).split("x");
                if (parts.size() == 2) {
                    value = QSize(parts[0].toInt(), parts[1].toInt());
                    meaningful = true;
                }
                break;
            }
            default: {
                QString str = QString::fromUtf8(envValue);
                if (!str.isEmpty() && str != "@Invalid()") {
                    value = str;
                    meaningful = true;
                }
            }
        }
        if (meaningful) {
            params->fromVariantMap({{meta.key, value}});
        }
    }
}
