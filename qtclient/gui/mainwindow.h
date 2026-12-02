#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <qvdchecklistview.h>
#include <qvdclient.h>

#include <QList>
#include <QMainWindow>
#include <QSsl>
#include <QStringListModel>
#include <QTimer>

#include "QSettings"
#include "backends/qvdbackend.h"
#include "backends/qvdnxbackend.h"
#include "backends/qvdxfreerdpbackend.h"
#include "commandlineparser.h"
#include "connectionstatistics.h"
#include "movingaverage.h"
#include "usbdevicelistmodel.h"
#include "usbip/usbdevicelist.h"

#include "credentialprovider.h"

namespace Ui {
class MainWindow;
}

class MainWindow : public QMainWindow {
    Q_OBJECT

   private:
    QVDClient *m_client;
    QVDBackend *m_backend = nullptr;
    QList<QString> items;

   public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    void setUI(bool enabled);
    void setConnectionPhase(const QString &text);
    void updateProgressLook();
    void bringToFront();
    bool connectionActive();
    void closeEvent(QCloseEvent *event);
#ifdef Q_OS_MACOS
    void changeEvent(QEvent *event) override;
    /// Logo claro (texto «QVD» en blanco) cuando macOS esta en modo oscuro.
    void updateLogo();
#endif
    void setMiscParameters(CommandLineParser::MiscParameters misc_params);

    // String keys for .ini only parameters
    static constexpr const char KEY_REMEMBER_PASSWORD[] = "remember_password";
    static constexpr const char KEY_SECOND_FACTOR[] = "second_factor";
    static constexpr const char KEY_SHARED_FOLDERS_ENABLED[] = "shared_folders_enabled";

   public slots:
    void setConnectionParms(QVDConnectionParameters *params);

    void connectToVM();
    void vmListReceived(const QList<QVDClient::VMInfo> &vmlist);
    void socketError(QAbstractSocket::SocketError error);
    void connectionEstablished();
    void vmConnected(int id);
    void sessionStarting();
    void vmPoweredDown(int id);
    void qvdBackend(QString protocol);
    void connectionError(QVDClient::ConnectionError error, QString error_desc);
    void connectionTerminated();
    void sslErrors(const QList<QSslError> &errors, const QList<QSslCertificate> &cert_chain, bool &continueConnection);
    void addSharedFolder();
    void removeSharedFolder();
    void enableSharedFoldersClicked();
    void credentialsFromProviderReady(const QString &username, const QString &password);
    void credentialsFromProviderFailed(const QString &error);

    void cancelButtonClicked();

   private slots:
    void backendTrafficInc(int64_t in, int64_t out);
    void printTraffic();
    void on_enableTwoFactorAuthCheck_toggled(bool checked);
    void usbDeviceListUpdated(bool success);
#ifdef Q_OS_MACOS
    // #141: USB service (qvd-usbipd) registration with SMAppService
    void macUsbServiceActivate();
    void macUsbServiceUpdateUi(const QString &error = QString());
#endif

   private:
    Ui::MainWindow *ui;
    void saveSettings();
    void loadSettings();
    void updateVersionInfo();
    QString getTimeZone();
    void setTabVisibility(QWidget *tab, bool visibility);

    void writeDefaultSetting(QSettings &settings, const QString &name, QVariant defaultValue = QVariant());

    QVDConnectionParameters *m_params = nullptr;
    QStringList m_shared_folders;
    QStringListModel m_shared_folders_model;
    QStringList m_environment_variables, m_system_evironments_variables;
    QVDListModel m_environment_variables_model;

    UsbDeviceList m_device_list;
    USBDeviceListModel m_usb_device_model;
    // Used to defer applying USB selections until after device list refresh completes
    QList<USBDevice> m_deferred_usb_selection;

    MovingAverage m_avg_in_15s{15000};
    MovingAverage m_avg_out_15s{15000};
    QTimer m_traffic_timer;
    ConnectionStatistics m_stats_window;
    CommandLineParser::MiscParameters m_misc_params;
    QList<CredentialProvider *> m_credential_providers;
#ifdef Q_OS_MACOS
    void setupMacUsbService();
    QWidget *m_usb_service_box = nullptr;
    class QLabel *m_usb_service_label = nullptr;
    class QPushButton *m_usb_service_button = nullptr;
    bool m_usb_service_retried = false;
    bool m_usb_service_was_enabled = false;
    bool m_usb_service_unresponsive = false;  // "enabled", but the last device list got no answer from it
#endif
};

#endif  // MAINWINDOW_H
