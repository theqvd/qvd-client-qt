#include "configloader.h"

#include <QCoreApplication>
#include <QSettings>

#include "passwordstore.h"
#include "qvdconnectionparameters.h"

ConfigLoader::ConfigLoader() {}

void ConfigLoader::mergeSystemScopeFallback(QSettings &settings) {
    QSettings systemSettings(QSettings::SystemScope, QCoreApplication::organizationName(), QCoreApplication::applicationName());
    const QStringList systemKeys = systemSettings.allKeys();
    for (const QString &key : systemKeys) {
        if (!settings.contains(key)) {
            settings.setValue(key, systemSettings.value(key));
        }
    }
}

QVDConnectionParameters *ConfigLoader::loadConnectionParameters() {
    QSettings settings;
    mergeSystemScopeFallback(settings);
    QVDConnectionParameters *params = new QVDConnectionParameters();

    qDebug() << "Loading settings";

    settings.beginGroup("Connection");
    // Use only keys defined in QVDConnectionParameters::allParameterKeys()
    const QStringList paramKeys = QVDConnectionParameters::allParameterKeys();
    for (const QString &key : paramKeys) {
        if (!settings.contains(key)) continue;
        if (key == QVDConnectionParameters::KEY_SECOND_FACTOR) {
            // One-time codes are never read from the preferences; codes saved
            // by older versions are deleted here too, not only in the GUI (#142)
            settings.remove(key);
            continue;
        }
        QVariant value = settings.value(key);

        // Handle special types
        if (key == QVDConnectionParameters::KEY_SHARED_USB_DEVICES) {
            params->setSharedUsbDevices(value.value<QList<USBDevice>>());
        } else if (key == QVDConnectionParameters::KEY_CONNECTION_SPEED) {
            // Accept both forms: the keyword form (e.g. "adsl", the
            // documented .ini syntax -- a raw toInt() here used to
            // silently map it to Modem/0 instead of erroring, qvd-client-qt#112
            // follow-up) and the legacy raw integer form, which is what
            // MainWindow::saveSettings() actually persists today
            // (ui->connectionTypeComboBox->currentData()). Rejecting the
            // integer form outright would silently reset every existing
            // .ini's saved connection speed back to the default on next
            // load.
            bool ok = false;
            auto speed = QVDConnectionParameters::connectionSpeedFromString(value.toString(), &ok);
            if (!ok) {
                int intValue = value.toInt(&ok);
                if (ok && intValue >= QVDConnectionParameters::Modem && intValue <= QVDConnectionParameters::Local) {
                    speed = static_cast<QVDConnectionParameters::ConnectionSpeed>(intValue);
                } else {
                    ok = false;
                }
            }
            if (ok) {
                params->setConnectionSpeed(speed);
            } else {
                qWarning() << "Invalid connection_speed value in .ini:" << value << "-- keeping default";
            }
        } else if (key == QVDConnectionParameters::KEY_ENVIRONMENT_VARIABLES) {
            params->setEnvironmentVariables(value.toStringList());
        } else if (key == QVDConnectionParameters::KEY_SHARED_FOLDERS) {
            params->setSharedFolders(value.toStringList());
        } else if (key == QVDConnectionParameters::KEY_PASSWORD) {
            params->setPassword(PasswordStore::unprotect(value.toByteArray()));
        } else {
            // For most keys, just set the QVariant directly
            params->fromVariantMap({{key, value}});
        }
    }
    settings.endGroup();

    return params;
}
