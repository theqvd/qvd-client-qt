// Default dimensions to use. These ensure the size in the UI file doesn't matter.
const int MAIN_WINDOW_WIDTH = 438;
const int MAIN_WINDOW_HEIGHT = 544;

#include <QPainter>
#include <QFile>
#ifdef Q_OS_MACOS
#include <QSvgRenderer>
#endif
#include "mainwindow.h"

#include <QStyle>
#include <QStyleFactory>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDebug>
#include <QFileDialog>
#include <QGuiApplication>
#include <QIcon>
#include <QPalette>
#include <QPixmap>
#include <QMessageBox>
#include <QSettings>
#include <QSslCertificate>
#include <QStandardItemModel>
#include <QStringListModel>
#include <QTimeZone>

#include "backends/qvdnxbackend.h"
#include "backends/qvdxfreerdpbackend.h"
#include "configloader.h"
#include "helpers/keyboarddetector.h"
#include "helpers/pathtools.h"
#include "listdialog.h"
#include "passwordstore.h"
#include "qvdconnectionparameters.h"
#include "sslcerthandler.h"
#include "sslerrordialog.h"
#include "ui_listdialog.h"
#include "ui_mainwindow.h"
#include "ui_sslerrordialog.h"
#include "usbip/usbdevice.h"
#include "usbip/usbdevicelist.h"
#include "versioninfo.h"

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent),
                                          ui(new Ui::MainWindow) {
    m_client = new QVDClient(this);

    QObject::connect(m_client, &QVDClient::socketError, this, &MainWindow::socketError);
    QObject::connect(m_client, &QVDClient::connectionEstablished, this, &MainWindow::connectionEstablished);
    QObject::connect(m_client, &QVDClient::vmListReceived, this, &MainWindow::vmListReceived);
    QObject::connect(m_client, &QVDClient::connectionError, this, &MainWindow::connectionError);
    QObject::connect(m_client, &QVDClient::connectionTerminated, this, &MainWindow::connectionTerminated);
    QObject::connect(m_client, &QVDClient::sslErrors, this, &MainWindow::sslErrors);
    QObject::connect(m_client, &QVDClient::vmConnected, this, &MainWindow::vmConnected);
    QObject::connect(m_client, &QVDClient::vmPoweredDown, this, &MainWindow::vmPoweredDown);
    QObject::connect(m_client, &QVDClient::sessionStarting, this, &MainWindow::sessionStarting);
    m_credential_providers = CredentialProviderRegistry::instance().createProviders(this);
    for (CredentialProvider *provider : m_credential_providers) {
        QObject::connect(provider, &CredentialProvider::credentialsReady, this, &MainWindow::credentialsFromProviderReady);
        QObject::connect(provider, &CredentialProvider::failed, this, &MainWindow::credentialsFromProviderFailed);
    }
    ui->setupUi(this);

    // Some room between the bar and "Cancel"; the phase line under it, smaller (secondary text).
    ui->progressLayout->setSpacing(12);
    QFont phase_font = ui->statusLabel->font();
    phase_font.setPointSizeF(phase_font.pointSizeF() - 1);
    ui->statusLabel->setFont(phase_font);
    updateProgressLook();

    // QString::fromUtf8() with an explicit UTF-8 byte sequence for the "(c)" symbol is used
    // instead of a raw u8"..." literal: on MSVC, a plain narrow/u8 literal containing a non-ASCII
    // character depends on the compiler's source-file encoding detection (see /utf-8 flag added
    // in qtclient/CMakeLists.txt), and can otherwise be mis-decoded (mojibake, e.g. "Â©").
    ui->copyright->setText(QString::fromUtf8("<a href=\"http://theqvd.com\">\xc2\xa9 %1 Qindel Group</a>")
                                .arg(VersionInfo::getBuildYear()));

    setWindowIcon(QIcon(":/pixmaps/qvd.ico"));
#ifdef Q_OS_MACOS
    updateLogo();
#endif

    ui->connectionTypeComboBox->addItem("Modem", QVDConnectionParameters::ConnectionSpeed::Modem);
    ui->connectionTypeComboBox->addItem("ISDN", QVDConnectionParameters::ConnectionSpeed::ISDN);
    ui->connectionTypeComboBox->addItem("ADSL", QVDConnectionParameters::ConnectionSpeed::ADSL);
    ui->connectionTypeComboBox->addItem("WAN", QVDConnectionParameters::ConnectionSpeed::WAN);
    ui->connectionTypeComboBox->addItem("LAN", QVDConnectionParameters::ConnectionSpeed::LAN);
    ui->connectionTypeComboBox->addItem("Local", QVDConnectionParameters::ConnectionSpeed::Local);

    m_shared_folders_model.setStringList(m_shared_folders);
    ui->sharedFoldersList->setModel(&m_shared_folders_model);

    m_system_evironments_variables = QProcessEnvironment::systemEnvironment().keys();
    m_environment_variables_model.setStringList(m_system_evironments_variables);
    ui->EnvVarList->setModel(&m_environment_variables_model);
    ui->EnvVarList->setSelectionMode(QAbstractItemView::SingleSelection);

    ui->sharedDevicesList->setModel(&m_usb_device_model);
    ui->sharedDevicesList->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->sharedDevicesList->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

    m_usb_device_model.setDeviceList(&m_device_list);
    // Connect AFTER setDeviceList so USBDeviceListModel::deviceListUpdated
    // (which populates the model rows) runs before this handler on the same
    // UsbDeviceList::updated signal -- otherwise the deferred .ini USB
    // selection is silently dropped because rowCount() is still 0 here (#125).
    QObject::connect(&m_device_list, &UsbDeviceList::updated, this, &MainWindow::usbDeviceListUpdated);
    m_device_list.refresh();

    // Ensure the first tab is selected
    ui->mainTabWidget->setCurrentWidget(ui->connectTab);
    ui->sharedResourcesTabWidget->setCurrentWidget(ui->SharedFolders);
#ifdef Q_OS_MACX
    // No USBIP on Mac currently
    ui->USBRedirection->setVisible(false);
    ui->enableUSBRedirectionCheck->setChecked(false);
    ui->enableUSBAutoReattachCheck->setChecked(false);

    int usb_redir_index = ui->sharedResourcesTabWidget->indexOf(ui->USBRedirection);
    ui->sharedResourcesTabWidget->removeTab(usb_redir_index);
#elif !QVD_ENABLE_USBIP
    // "sin USBIP" build (#122): there is no helper/service behind this tab at
    // all, so don't show a panel that looks functional but silently fails
    // every time. Remove it outright, same as the Mac case above.
    ui->USBRedirection->setVisible(false);
    ui->enableUSBRedirectionCheck->setChecked(false);
    ui->enableUSBAutoReattachCheck->setChecked(false);

    int usb_redir_index = ui->sharedResourcesTabWidget->indexOf(ui->USBRedirection);
    ui->sharedResourcesTabWidget->removeTab(usb_redir_index);
#endif

    // Ensure the window's size is the smallest possible
    resize(MAIN_WINDOW_WIDTH, MAIN_WINDOW_HEIGHT);

    updateVersionInfo();
    loadSettings();

    // Set default object focus
    ui->lineEdit_username->setFocus();
}

MainWindow::~MainWindow() {
    delete ui;
}

/**
 * @brief Sets up the main UI
 *
 * When the main UI is enabled, we're not inside a connection. Login info can be edited.
 * When the main UI is disabled, we're in an active conection. The connection can be canceled.
 *
 * @param enabled Whether it's to be enabled
 */
void MainWindow::setUI(bool enabled) {
    // We want to enable/disable everything inside the connectionLayout
    for (int i = 0; i < ui->connectionLayout->count(); ++i) {
        QWidget *w = ui->connectionLayout->itemAt(i)->widget();
        if (w) {
            w->setEnabled(enabled);
        }
    }

    ui->cancelButton->setEnabled(!enabled);

    if (enabled) {
        setConnectionPhase(QString());
        ui->progressBar->setMaximum(100);
        ui->progressBar->setValue(0);
        ui->connectButton->setEnabled(true);
        ui->cancelButton->setEnabled(false);
        m_traffic_timer.stop();
    } else {
        ui->progressBar->setMaximum(0);
        ui->progressBar->setValue(0);
        ui->connectButton->setEnabled(false);
        ui->cancelButton->setEnabled(true);
        m_traffic_timer.start(15000);
    }
}

/// Line under the progress bar with what the connection is waiting for (empty: nothing).
void MainWindow::setConnectionPhase(const QString &text) {
    ui->statusLabel->setText(text);
}

/// Colours of the progress area that follow the theme (also called when macOS switches light/dark).
void MainWindow::updateProgressLook() {
    QPalette label_palette = palette();
    QColor secondary = label_palette.color(QPalette::WindowText);
    secondary.setAlphaF(0.6);
    label_palette.setColor(QPalette::WindowText, secondary);
    ui->statusLabel->setPalette(label_palette);

#ifdef Q_OS_MACOS
    // The native macOS indeterminate bar is nearly invisible (in dark mode it is not seen at all).
    // A thin bar instead, centred on the button: Fusion (which animates the indeterminate state)
    // with a style sheet in the theme colours, the selection colour toned down in light mode.
    if (!ui->progressBar->property("qvdThinBar").toBool()) {
        if (QStyle *fusion = QStyleFactory::create("Fusion")) {
            fusion->setParent(ui->progressBar);
            ui->progressBar->setStyle(fusion);
        }
        ui->progressBar->setFixedHeight(6);
        ui->progressLayout->setAlignment(ui->progressBar, Qt::AlignVCenter);
        ui->progressBar->setProperty("qvdThinBar", true);
    }
    const QPalette p = palette();
    QColor groove = p.color(QPalette::WindowText);
    groove.setAlphaF(0.12);
    QColor chunk = p.color(QPalette::Highlight);
    if (p.color(QPalette::Window).lightness() > 128)
        chunk = chunk.darker(150);
    ui->progressBar->setStyleSheet(QString("QProgressBar { border: none; border-radius: 3px; background-color: %1; }"
                                           "QProgressBar::chunk { border-radius: 3px; background-color: %2; }")
                                       .arg(groove.name(QColor::HexArgb), chunk.name()));
#endif
}

void MainWindow::sessionStarting() {
    setConnectionPhase(tr("Opening the session..."));
}

bool MainWindow::connectionActive() {
    return !ui->centralWidget->isEnabled();
}

void MainWindow::connectToVM() {
    qInfo() << "Connecting to " << ui->serverLineEdit->text();

    setUI(false);
    setConnectionPhase(tr("Connecting..."));
    QSettings settings;

    saveSettings();

    if (ui->serverLineEdit->text().trimmed().isEmpty()) {
        QMessageBox::critical(this, tr("QVD"), tr("Server is not set.\nPlease configure a server to connect to."));
        setUI(true);
        m_stats_window.disconnectBackend();
        ui->mainTabWidget->setCurrentWidget(ui->settingsTab);
        ui->serverLineEdit->setFocus(Qt::FocusReason::OtherFocusReason);
        return;
    }

    auto speed = static_cast<QVDConnectionParameters::ConnectionSpeed>(ui->connectionTypeComboBox->currentData().toInt());

    settings.beginGroup("Connection");

    m_params->setPrinting(ui->enablePrintingCheck->isChecked());

    m_params->setFullscreen(ui->fullScreenCheck->isChecked());

    m_params->setSharedFolders(ui->enableSharedFoldersCheck->isChecked() ? m_shared_folders : QStringList());

    m_params->setKeyboard(KeyboardDetector::getKeyboardLayout());
    if (ui->enableTwoFactorAuthCheck->isChecked()) {
        m_params->setSecondFactor(ui->lineEdit_second_factor->text());
    } else {
        m_params->setSecondFactor("");
    }

    QString host = ui->serverLineEdit->text();

    if (host.contains(':')) {
        m_params->setHost(host.split(':')[0]);
        m_params->setPort(quint16(settings.value("port", host.split(':')[1]).toInt()));
    } else {
        m_params->setHost(ui->serverLineEdit->text());
        m_params->setPort(quint16(settings.value("port", QString::number(QVDConnectionParameters::DEFAULT_PORT)).toInt()));
    }

    m_params->setConnectionSpeed(speed);
    m_params->setUsb_forwarding(ui->enableUSBRedirectionCheck->isChecked());
    m_params->setUsbReattachEnable(ui->enableUSBAutoReattachCheck->isChecked());
    m_params->setSharedUsbDevices(m_usb_device_model.getSelectedDevices());
    m_params->setAudio(ui->enableAudioCheck->isChecked());
    m_params->setMicrophone(ui->enableMicrophoneCheck->isChecked());
    m_params->setTimezone(getTimeZone());
    m_params->setUsername(ui->lineEdit_username->text());
    m_params->setPassword(ui->lineEdit_password->text());

    if (settings.contains("nxagent_extra_args")) {
        m_params->setNxagent_extra_args(settings.value("nxagent_extra_args").toString());
    }

    if (settings.contains("xfreerdp_extra_args")) {
        m_params->setXfreerdp_extra_args(settings.value("xfreerdp_extra_args").toString());
    }

    if (settings.contains("geometry")) {
        m_params->setGeometry(QSize(settings.value("geometry").toSize()));
    }

    settings.endGroup();

    qInfo() << "Connecting with parameters " << *m_params;

    m_client->setParameters(m_params);
    m_client->connectToQVD();
}

void MainWindow::qvdBackend(QString protocol) {
    qInfo() << "Selected " << protocol << " as QVD Backend";

    QSettings settings;
    QVDConnectionParameters *params = m_client ? m_client->parameters() : nullptr;
    saveSettings();
    settings.beginGroup("Connection");

    if (protocol == "rdp") {
        QVDXfreerdpBackend *xfreerdp_backend = new QVDXfreerdpBackend(this);

        xfreerdp_backend->setParameters(params);
        m_client->setBackend(xfreerdp_backend);
        m_stats_window.connectToBackend(xfreerdp_backend);
        setUI(false);

        if (settings.value("enable_networkTraffic").toBool()) {
            connect(xfreerdp_backend, &QVDBackend::totalTrafficIncrement, this, &MainWindow::backendTrafficInc);
            connect(&m_traffic_timer, &QTimer::timeout, this, &MainWindow::printTraffic);
        }

        if (settings.contains("xfreerdp_extra_args") && params) {
            params->setXfreerdp_extra_args(settings.value("xfreerdp_extra_args").toString());
        }

        xfreerdp_backend->setParameters(params);
        m_client->setBackend(xfreerdp_backend);
        m_stats_window.connectToBackend(xfreerdp_backend);
        setUI(false);
    } else if (protocol == "nx") {
        QVDNXBackend *nx_backend = new QVDNXBackend(this);

        if (settings.value("enable_networkTraffic").toBool()) {
            connect(nx_backend, &QVDBackend::totalTrafficIncrement, this, &MainWindow::backendTrafficInc);
            connect(&m_traffic_timer, &QTimer::timeout, this, &MainWindow::printTraffic);
        }

        if (settings.contains("nxagent_extra_args") && params) {
            params->setNxagent_extra_args(settings.value("nxagent_extra_args").toString());
        }

        nx_backend->setParameters(params);
        m_client->setBackend(nx_backend);
        m_stats_window.connectToBackend(nx_backend);
    }
}

void MainWindow::vmListReceived(const QList<QVDClient::VMInfo> &vmlist) {
    int selected = -1;
    QString protocol = "";

    if (vmlist.length() == 1) {
        selected = vmlist[0].id;
        protocol = vmlist[0].protocol;
        qDebug() << "Only one VM available, auto-connecting to VM id " << selected << ", using " << protocol << " protocol";
    } else {
        ListDialog *dlg = new ListDialog(this);
        dlg->resize(350, 150);
        dlg->DisplayVMs(vmlist);

        if (dlg->exec() == QDialog::Accepted) {
            selected = dlg->getSelectedVM();
            protocol = dlg->getSelectedProtocol();
        }

        delete dlg;
        qDebug() << "Selected VM id: " << selected << ", using " << protocol << " protocol";
    }

    if (selected > 0) {
        // The server starts the VM while it answers connect_to_vm: the longest wait (~45 s).
        setConnectionPhase(tr("Starting the VM..."));
        if (ui->restartSession->isChecked()) {
            ui->restartSession->setChecked(false);
            qvdBackend(protocol);
            m_client->stopVM(selected);
        } else {
            qvdBackend(protocol);
            m_client->connectToVM(selected);
        }
    } else {
        m_client->disconnectFromQVD();
    }
}

void MainWindow::socketError(QAbstractSocket::SocketError error) {
    qWarning() << "socketError " << error << " connecting with " << m_client->parameters();
    qWarning() << "Socket error: " << m_client->getSocket()->errorString();
    qWarning() << "Socket error: " << m_client->getSocket()->error();

    if (!connectionActive()) {
        // This ensures the error only happens once
        QString message = tr("Failed to connect to QVD at %1:%2\n%3")
                              .arg(m_client->parameters() ? m_client->parameters()->host() : QString())
                              .arg(m_client->parameters() ? m_client->parameters()->port() : QVDConnectionParameters::DEFAULT_PORT)
                              .arg(m_client->getSocket()->errorString());

        bringToFront();
        QMessageBox::critical(this, tr("QVD"), message);

        setUI(true);
        m_stats_window.disconnectBackend();
    }
}

void MainWindow::connectionEstablished() {
    m_client->requestVMList();
}

void MainWindow::vmConnected(int id) {
    qInfo() << "Connection to VM " << id << "established";
    this->hide();
}

void MainWindow::vmPoweredDown(int id) {
    qInfo() << "VM " << id << "was powered down";
    m_client->connectToVM(id);
}

void MainWindow::connectionError(QVDClient::ConnectionError error, QString error_desc) {
    QString errstr;

    switch (error) {
        case QVDClient::ConnectionError::None:
            errstr = tr("Bug: no error");
            break;
        case QVDClient::ConnectionError::AuthenticationError:
            errstr = tr("Authentication error");
            break;
        case QVDClient::ConnectionError::ProtocolError:
            errstr = tr("Protocol error");
            break;
        case QVDClient::ConnectionError::Unexpected:
            errstr = tr("Internal error");
            break;
        case QVDClient::ConnectionError::Timeout:
            errstr = tr("Timeout");
            break;
        case QVDClient::ConnectionError::VMStartError:
            errstr = tr("Error when starting the VM");
            break;
        case QVDClient::ConnectionError::ServerBlocked:
            errstr = tr("Server blocked");
            break;
        case QVDClient::ConnectionError::ServerError:
            errstr = tr("Server error");
            break;
        case QVDClient::ConnectionError::XServerError:
            errstr = tr("X Server error");
            break;
        case QVDClient::ConnectionError::BackendError:
            errstr = tr("Backend error");
            break;
    }

    qCritical() << "Connection error " << error << ": " << error_desc;

    bringToFront();
    QMessageBox::critical(this, tr("QVD"), errstr + "\n" + error_desc);

    setUI(true);
    m_stats_window.disconnectBackend();
}

void MainWindow::connectionTerminated() {
    qInfo() << "Connection terminated";
    setUI(true);
    m_stats_window.disconnectBackend();
    bringToFront();
}

/// Shows the window to the user: also when it was minimized (e.g. during the connection) or
/// hidden for the session. Without this, a window minimized while connecting stayed minimized
/// when the session ended and there was no way to connect again.
void MainWindow::bringToFront() {
    if (isMinimized())
        showNormal();
    else
        show();
    raise();
    activateWindow();
}

void MainWindow::sslErrors(const QList<QSslError> &errors, const QList<QSslCertificate> &cert_chain, bool &continueConnection) {
    qInfo() << "In sslErrors";
    if (m_client && m_client->parameters()) {
        qDebug() << "sslErrors: parameters =" << *m_client->parameters();  // operator<< oculta las credenciales
    }

    // Check if all certs are trusted
    bool allTrusted = true;
    for (const auto &cert : cert_chain) {
        if (!isCertificateTrusted(cert)) {
            allTrusted = false;
            break;
        }
    }

    if (allTrusted) {
        qInfo() << "All certs in the chain have been previously accepted";
        continueConnection = true;
        return;
    }

    SSLErrorDialog *dlg = new SSLErrorDialog(this, m_client ? m_client->parameters() : nullptr);
    dlg->resize(700, 380);
    dlg->displayErrors(errors, cert_chain);

    // Only exec if not auto-accepted
    if (dlg->result() == 0) {
        dlg->exec();
    }

    qInfo() << "Dialog result: " << dlg->result();
    continueConnection = (dlg->result() > 0);

    if (dlg->result() == 2) {
        // Save all certs in the chain as trusted
        for (const auto &cert : cert_chain) {
            saveAcceptedCertificate(cert);
        }
    }
}

void MainWindow::addSharedFolder() {
    QString folder = QFileDialog::getExistingDirectory(this, tr("Select a folder to share"), QDir::home().path());
    if (folder.isEmpty()) {
        // User cancelled the dialog; nothing to add.
        return;
    }
    m_shared_folders.append(folder);
    m_shared_folders.removeDuplicates();
    m_shared_folders_model.setStringList(m_shared_folders);
}

void MainWindow::removeSharedFolder() {
    auto selmodel = ui->sharedFoldersList->selectionModel();
    auto current = selmodel->currentIndex();

    if (current.isValid()) {
        m_shared_folders.removeAt(current.row());
        m_shared_folders_model.setStringList(m_shared_folders);
    }
}

void MainWindow::enableSharedFoldersClicked() {
    bool enabled = ui->enableSharedFoldersCheck->checkState() == Qt::CheckState::Checked;
    ui->sharedFoldersList->setEnabled(enabled);
    ui->addSharedFolderButton->setEnabled(enabled);
    ui->removeSharedFolderButton->setEnabled(enabled);
}

void MainWindow::credentialsFromProviderFailed(const QString &error) {
    qCritical() << "Credential provider failed:" << error;
    ui->lineEdit_username->setDisabled(false);
    ui->lineEdit_password->setDisabled(false);
    ui->usernameLabel->setDisabled(false);
    ui->passwordLabel->setDisabled(false);
    ui->rememberPasswordCheck->setDisabled(false);

    QMessageBox errorBox;
    errorBox.setWindowTitle("QVD Client");
    errorBox.setText("Error trying to get the credentials:\n" + error);
    errorBox.setIcon(QMessageBox::Critical);
    errorBox.exec();
}

void MainWindow::credentialsFromProviderReady(const QString &username, const QString &password) {
    qDebug() << "Filling in the credentials from the credential provider";
    ui->lineEdit_username->setDisabled(true);
    ui->lineEdit_password->setDisabled(true);
    ui->usernameLabel->setDisabled(true);
    ui->passwordLabel->setDisabled(true);
    ui->rememberPasswordCheck->setDisabled(true);

    ui->lineEdit_username->setText(username);
    ui->lineEdit_password->setText(password);
    ui->rememberPasswordCheck->setCheckState(Qt::CheckState::Unchecked);

    // The provider supplies the password every time, we don't want to save it to the config file.
    ui->rememberPasswordCheck->setChecked(false);
}

void MainWindow::cancelButtonClicked() {
    qWarning() << "Cancelling active connection";
    m_client->disconnectFromQVD();
}

void MainWindow::backendTrafficInc(int64_t in, int64_t out) {
    m_avg_in_15s.add(in);
    m_avg_out_15s.add(out);
}

void MainWindow::printTraffic() {
    qInfo() << "Traffic avg in =" << m_avg_in_15s.getAverage() << "bytes/s; out =" << m_avg_out_15s.getAverage() << "bytes/s";
}

void MainWindow::saveSettings() {
    QSettings settings;

    qDebug() << "Saving settings";

    settings.beginGroup("UI");

    writeDefaultSetting(settings, "settingsTabVisible", true);
    writeDefaultSetting(settings, "versionTabVisible", true);
    writeDefaultSetting(settings, "rememberPasswordVisible", true);
    writeDefaultSetting(settings, "restartSessionVisible", true);

    settings.endGroup();

    settings.beginGroup("Connection");

    // Save all QVDConnectionParameters keys using the canonical names, iterating where possible
    QString host = ui->serverLineEdit->text();
    QString port = QString::number(QVDConnectionParameters::DEFAULT_PORT);
    if (!host.isEmpty() && host.contains(":")) {
        QStringList parts = host.split(":");
        host = parts[0];
        port = parts[1];
    }
    for (const QString &key : QVDConnectionParameters::allParameterKeys()) {
        if (key == QVDConnectionParameters::KEY_HOST) {
            settings.setValue(key, host);
        } else if (key == QVDConnectionParameters::KEY_PORT) {
            settings.setValue(key, port);
        } else if (key == QVDConnectionParameters::KEY_USERNAME) {
            settings.setValue(key, ui->lineEdit_username->text());
        } else if (key == QVDConnectionParameters::KEY_PASSWORD) {
            if (ui->rememberPasswordCheck->isChecked())
                settings.setValue(key, PasswordStore::protect(ui->lineEdit_password->text()));
            else {
                settings.setValue(key, "");
                PasswordStore::forget();
            }
        } else if (key == QVDConnectionParameters::KEY_SECOND_FACTOR) {
            settings.setValue(key, ui->lineEdit_second_factor->text());
        } else if (key == QVDConnectionParameters::KEY_CONNECTION_SPEED) {
            settings.setValue(key, ui->connectionTypeComboBox->currentData());
        } else if (key == QVDConnectionParameters::KEY_FULLSCREEN) {
            settings.setValue(key, ui->fullScreenCheck->isChecked());
        } else if (key == QVDConnectionParameters::KEY_PRINTING) {
            settings.setValue(key, ui->enablePrintingCheck->isChecked());
        } else if (key == QVDConnectionParameters::KEY_USB_FORWARDING) {
            settings.setValue(key, ui->enableUSBRedirectionCheck->isChecked());
        } else if (key == QVDConnectionParameters::KEY_USB_REATTACH_ENABLE) {
            settings.setValue(key, ui->enableUSBAutoReattachCheck->isChecked());
        } else if (key == QVDConnectionParameters::KEY_ENVIRONMENT_VARIABLES) {
            settings.setValue(key, m_environment_variables);
        } else if (key == QVDConnectionParameters::KEY_SHARED_FOLDERS) {
            settings.setValue(key, m_shared_folders);
        } else if (key == QVDConnectionParameters::KEY_AUDIO) {
            settings.setValue(key, ui->enableAudioCheck->isChecked());
        } else if (key == QVDConnectionParameters::KEY_MICROPHONE) {
            settings.setValue(key, ui->enableMicrophoneCheck->isChecked());
        } else if (key == QVDConnectionParameters::KEY_AUDIO_COMPRESSION) {
            settings.setValue(key, true);  // or from UI if available
        } else if (key == QVDConnectionParameters::KEY_TIMEZONE) {
            settings.setValue(key, getTimeZone());
        } else if (key == QVDConnectionParameters::KEY_SHARED_USB_DEVICES) {
            // Persist the user's *intended* selection, not just the devices
            // currently plugged in: a device picked while connected should
            // stay remembered even if the app happens to close while it's
            // unplugged (see issue #34).
            QList<USBDevice> selectedDevices = this->m_usb_device_model.getDesiredSelection();
            QStringList serialized;
            for (const USBDevice &dev : selectedDevices) {
                QString s = dev.serialize();
                if (!s.isEmpty()) serialized << s;
            }
            // Clear any legacy array-based representation before writing the new serialized list
            settings.remove(key);  // removes key and children like shared_usb_devices/size etc.
            qDebug() << "Saving" << serialized.size() << "USB devices:" << serialized;
            settings.setValue(key, serialized);
        }
        // Add more else ifs for new keys/UI widgets as needed
    }
    // Persist remember_password flag explicitly (not part of parameter meta list)
    settings.setValue(MainWindow::KEY_REMEMBER_PASSWORD, ui->rememberPasswordCheck->isChecked());
    // Persist the shared-folders enable/disable state independently of the folder
    // list itself (not part of parameter meta list), so disabling it without
    // clearing the configured paths survives an app restart (issue #81).
    settings.setValue(MainWindow::KEY_SHARED_FOLDERS_ENABLED, ui->enableSharedFoldersCheck->isChecked());

    settings.endGroup();
}

void MainWindow::loadSettings() {
    QSettings settings;
    // Seed missing keys from SystemScope before any read below (qvd-client-qt#102).
    ConfigLoader::mergeSystemScopeFallback(settings);

    qDebug() << "Loading MainWindow::loadSettings";

    settings.beginGroup("UI");
    bool settingsVisible = settings.value("settingsTabVisible", true).toBool();
    bool versionVisible = settings.value("versionTabVisible", true).toBool();
    bool rememberPasswordVisible = settings.value("rememberPasswordVisible", true).toBool();
    bool restartSessionVisible = settings.value("restartSessionVisible", true).toBool();

    setTabVisibility(ui->settingsTab, settingsVisible);
    setTabVisibility(ui->versionTab, versionVisible);

    ui->rememberPasswordCheck->setVisible(rememberPasswordVisible);
    ui->restartSession->setVisible(restartSessionVisible);

    settings.endGroup();

    settings.beginGroup("Connection");

    // Load all QVDConnectionParameters keys using the canonical names, iterating where possible
    QString host, port;
    for (const QString &key : QVDConnectionParameters::allParameterKeys()) {
        if (key == QVDConnectionParameters::KEY_HOST) {
            host = settings.value(key).toString();
        } else if (key == QVDConnectionParameters::KEY_PORT) {
            port = settings.value(key, QString::number(QVDConnectionParameters::DEFAULT_PORT)).toString();
        } else if (key == QVDConnectionParameters::KEY_USERNAME) {
            ui->lineEdit_username->setText(settings.value(key).toString());
        } else if (key == QVDConnectionParameters::KEY_PASSWORD) {
            if (ui->lineEdit_password) {
                bool legacyPassword = false;
                const QString pw = PasswordStore::unprotect(settings.value(key).toByteArray(), &legacyPassword);
                ui->lineEdit_password->setText(pw);
                if (legacyPassword && !pw.isEmpty())
                    settings.setValue(key, PasswordStore::protect(pw));  // migración: Base64 -> DPAPI / llavero
            }
        } else if (key == QVDConnectionParameters::KEY_SECOND_FACTOR) {
            ui->lineEdit_second_factor->setText(settings.value(key).toString());
        } else if (key == QVDConnectionParameters::KEY_CONNECTION_SPEED) {
            QVariant speedVal = settings.value(key, QVDConnectionParameters::ADSL);
            for (int i = 0; i < ui->connectionTypeComboBox->count(); i++) {
                if (ui->connectionTypeComboBox->itemData(i) == speedVal) {
                    ui->connectionTypeComboBox->setCurrentIndex(i);
                    break;
                }
            }
        } else if (key == QVDConnectionParameters::KEY_FULLSCREEN) {
            ui->fullScreenCheck->setChecked(settings.value(key).toBool());
        } else if (key == QVDConnectionParameters::KEY_PRINTING) {
            ui->enablePrintingCheck->setChecked(settings.value(key).toBool());
        } else if (key == QVDConnectionParameters::KEY_USB_FORWARDING) {
            ui->enableUSBRedirectionCheck->setChecked(settings.value(key).toBool());
        } else if (key == QVDConnectionParameters::KEY_USB_REATTACH_ENABLE) {
            ui->enableUSBAutoReattachCheck->setChecked(settings.value(key).toBool());
        } else if (key == QVDConnectionParameters::KEY_ENVIRONMENT_VARIABLES) {
            m_environment_variables = settings.value(key).toStringList();
        } else if (key == QVDConnectionParameters::KEY_SHARED_FOLDERS) {
            m_shared_folders = settings.value(key).toStringList();
            m_shared_folders_model.setStringList(m_shared_folders);
            enableSharedFoldersClicked();
        } else if (key == QVDConnectionParameters::KEY_AUDIO) {
            ui->enableAudioCheck->setChecked(settings.value(key).toBool());
        } else if (key == QVDConnectionParameters::KEY_MICROPHONE) {
            ui->enableMicrophoneCheck->setChecked(settings.value(key).toBool());
        } else if (key == QVDConnectionParameters::KEY_SHARED_USB_DEVICES) {
            QList<USBDevice> usbList;
            QVariant usbVar = settings.value(key);
            if (usbVar.canConvert<QStringList>()) {
                QStringList sl = usbVar.toStringList();
                for (const QString &entry : sl) {
                    USBDevice dev = USBDevice::deserialize(entry.trimmed());
                    if (dev.isValid()) usbList << dev;
                }
            } else if (usbVar.type() == QVariant::String) {
                // Stored as a single comma-separated string
                QString raw = usbVar.toString();
                if (!raw.isEmpty()) {
                    QStringList parts = raw.split(',', Qt::SkipEmptyParts);
                    for (QString p : parts) {
                        p = p.trimmed();
                        USBDevice dev = USBDevice::deserialize(p);
                        if (dev.isValid()) usbList << dev;
                    }
                }
            }
            if (!usbList.isEmpty()) {
                QStringList dbg;
                for (const auto &d : usbList) dbg << d.serialize();
                qDebug() << "Deserialized" << usbList.size() << "USB devices from settings:" << dbg;
            } else {
                qDebug() << "No USB devices deserialized from settings (value type=" << usbVar.type() << ")";
            }
            // If device list not yet populated (model empty) defer applying selection until after refresh
            if (m_usb_device_model.rowCount(QModelIndex()) == 0 && !usbList.isEmpty()) {
                qDebug() << "Deferring USB selection of" << usbList.size() << "devices (model empty)";
                m_deferred_usb_selection = usbList;
            } else if (!usbList.isEmpty()) {
                qDebug() << "Applying USB selection immediately for" << usbList.size() << "devices";
                m_usb_device_model.setSelectedDevices(usbList);
            }
        }
        // Add more else ifs for new keys/UI widgets as needed
    }
    // Restore the shared-folders enable/disable state independently of the
    // folder list (issue #81): without this key (older config files), fall
    // back to the previous "list not empty" heuristic for backward compat.
    ui->enableSharedFoldersCheck->setChecked(
        settings.value(MainWindow::KEY_SHARED_FOLDERS_ENABLED, !m_shared_folders.isEmpty()).toBool());
    // Set host/port field
    if (!host.isEmpty()) {
        if (!port.isEmpty()) {
            ui->serverLineEdit->setText(host + ":" + port);
        } else {
            ui->serverLineEdit->setText(host);
        }
    }

    enableSharedFoldersClicked();

    // USB redirection checkbox already set via KEY_USB_FORWARDING (usb_forwarding). For backward compatibility,
    // if the new key wasn't present but legacy enable_usb_redirection exists, apply its value.
    if (!settings.contains(QVDConnectionParameters::KEY_USB_FORWARDING) && settings.contains("enable_usb_redirection")) {
        ui->enableUSBRedirectionCheck->setChecked(settings.value("enable_usb_redirection").toBool());
    }

    settings.endGroup();

    // Ensure the second factor auth field is appropriately visible or not
    on_enableTwoFactorAuthCheck_toggled(ui->enableTwoFactorAuthCheck->isChecked());
    QString username, password;
    bool rememberPassword = false;
    for (CredentialProvider *provider : m_credential_providers) {
        if (provider->start(settings)) {
            qInfo() << "A credential provider is enabled";
            // The provider fills in the credentials; don't load the stored ones.
            return;
        }
    }

    settings.beginGroup("Connection");
    username = settings.value(QVDConnectionParameters::KEY_USERNAME).toString();
    bool legacyPassword = false;
    password = PasswordStore::unprotect(settings.value("password").toByteArray(), &legacyPassword);
    if (legacyPassword && !password.isEmpty())
        settings.setValue("password", PasswordStore::protect(password));  // migración: Base64 -> DPAPI / llavero
    rememberPassword = settings.value(MainWindow::KEY_REMEMBER_PASSWORD, !password.isEmpty()).toBool();
    settings.endGroup();
    ui->lineEdit_username->setText(username);
    ui->rememberPasswordCheck->setChecked(rememberPassword);
    ui->lineEdit_password->setText(password);
}

void MainWindow::updateVersionInfo() {
    QString verText = "";
    QTextStream verStr(&verText);

    if (VersionInfo::isRunningFromSource()) {
        verStr << tr("Running from source\n");
    } else {
        verStr << "QVD Client " << VersionInfo::getFullVersion() << "\n";
        verStr << QString::fromUtf8(u8"\u00a9 Qindel Group ") << VersionInfo::getBuildYear() << "\n\n";
        verStr << "Build " << VersionInfo::getBuild() << "\n";
    }

    if (!VersionInfo::getCommit().isEmpty()) {
        verStr << "Git commit " << VersionInfo::getCommit() << "\n";
    }

    verStr.flush();

    ui->versionInfoEdit->document()->setPlainText(verText);
}

#ifdef Q_OS_MACOS
void MainWindow::updateLogo()
{
    // Logo vectorial (mariquita + letras QVD del logo corporativo) dibujado a la resolucion real de la
    // pantalla. Modo claro: letras en negro de marca. Modo oscuro: version invertida (letras claras),
    // sin fondo; al ser vectorial no hay dientes de sierra.
    const bool dark = QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
    QFile f(":/pixmaps/qvd-logo.svg");
    f.open(QIODevice::ReadOnly);
    QByteArray data = f.readAll();
    if (dark)
        data.replace("fill=\"#1a1a1a\"", "fill=\"#ececec\"");
    QSvgRenderer svg(data);
    const QSize logo_size(385, 196);
    const qreal dpr = devicePixelRatioF();
    QPixmap pm(logo_size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing);
    svg.render(&painter, QRectF(0, 0, logo_size.width(), logo_size.height()));
    painter.end();
    ui->logoLabel->setPixmap(pm);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        updateLogo();
        updateProgressLook();
    }
}
#endif

void MainWindow::closeEvent(QCloseEvent *event) {
    saveSettings();
    //    if (settings_cert.value("Accept").toString() != "0")
    //    {
    event->accept();
    //    }
}

void MainWindow::setMiscParameters(CommandLineParser::MiscParameters misc_params) {
    m_misc_params = misc_params;

    ui->showBandwidthGraphCheck->setVisible(m_misc_params.enableExperimentalFeatures);
}

void MainWindow::setConnectionParms(QVDConnectionParameters *params) {
    if (m_params)
        delete m_params;
    m_params = params;
    if (m_params) {
        // Host and port
        ui->serverLineEdit->setText(m_params->host() + ":" + QString::number(m_params->port() == 0 ? QVDConnectionParameters::DEFAULT_PORT : m_params->port()));
        // Username, password, second factor
        ui->lineEdit_username->setText(m_params->username());
        ui->lineEdit_password->setText(m_params->password());
        ui->lineEdit_second_factor->setText(m_params->secondFactor());
        // USB forwarding
        if (ui->enableUSBRedirectionCheck)
            ui->enableUSBRedirectionCheck->setChecked(m_params->usb_forwarding());
        if (ui->enableUSBAutoReattachCheck)
            ui->enableUSBAutoReattachCheck->setChecked(m_params->usbReattachEnable());
        // Shared USB devices
        m_usb_device_model.setSelectedDevices(m_params->sharedUsbDevices());
        // Shared folders (issue #81): on a normal GUI startup the params'
        // folder list is the very same ini list loadSettings() already
        // restored (ConfigLoader::loadConnectionParameters() reads the same
        // file), so re-deriving the checkbox from "list not empty" here would
        // clobber the persisted shared_folders_enabled state. Only re-derive
        // when the list actually differs (folders supplied via CLI/env),
        // where implicit "non-empty => enabled" is the expected behavior.
        if (m_params->sharedFolders() != m_shared_folders) {
            ui->enableSharedFoldersCheck->setChecked(!m_params->sharedFolders().isEmpty());
            m_shared_folders = m_params->sharedFolders();
            m_shared_folders_model.setStringList(m_shared_folders);
        }
        // Keep the folder list widget's enabled state in sync with the checkbox
        enableSharedFoldersClicked();
        // Audio, microphone, printing, fullscreen
        ui->enableAudioCheck->setChecked(m_params->audio());
        ui->enableMicrophoneCheck->setChecked(m_params->microphone());
        ui->enablePrintingCheck->setChecked(m_params->printing());
        ui->fullScreenCheck->setChecked(m_params->fullscreen());
        // Connection type (combo box)
        int idx = ui->connectionTypeComboBox->findData(m_params->connectionSpeed());
        if (idx >= 0)
            ui->connectionTypeComboBox->setCurrentIndex(idx);
        // Timezone
        // (if you have a timezone field, set it here)
    }
}

QString MainWindow::getTimeZone() {
    QString iana_id(QTimeZone::systemTimeZoneId());
    qInfo() << "Detected timezone: " << iana_id;
    return iana_id;
}

void MainWindow::setTabVisibility(QWidget *tab, bool visibility) {
    for (int i = 0; i < ui->mainTabWidget->count(); i++) {
        if (ui->mainTabWidget->widget(i) == tab) {
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
            ui->mainTabWidget->setTabEnabled(i, visibility);
#else
            ui->mainTabWidget->setTabVisible(i, visibility);
#endif
        }
    }
}

void MainWindow::writeDefaultSetting(QSettings &settings, const QString &name, QVariant defaultValue) {
    settings.setValue(name, settings.value(name, defaultValue));
}

void MainWindow::on_enableTwoFactorAuthCheck_toggled(bool checked) {
    ui->secondFactorLabel->setVisible(checked);
    ui->lineEdit_second_factor->setVisible(checked);
}

void MainWindow::usbDeviceListUpdated(bool success) {
    if (!success) {
        qWarning() << "USB device list update reported failure";
        return;
    }
    if (!m_deferred_usb_selection.isEmpty() && m_usb_device_model.rowCount(QModelIndex()) > 0) {
        qDebug() << "Applying deferred USB selection in updated() for" << m_deferred_usb_selection.size() << "devices";
        m_usb_device_model.setSelectedDevices(m_deferred_usb_selection);
        m_deferred_usb_selection.clear();
    }
}
