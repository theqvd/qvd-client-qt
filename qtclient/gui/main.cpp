#include <QApplication>
#include <QCommandLineParser>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QMessageBox>
#include <QSettings>
#include <QTextStream>
#include <QTranslator>
#include <cstdlib>

#include "helpers/pathtools.h"
#include "qvdconnectionparameters.h"
#ifdef Q_OS_MACOS
#include "usbip/macos/qvdusbservice.h"
#endif

#ifdef Q_OS_UNIX
#include <QSocketNotifier>
#include <cstring>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "commandlineparser.h"
#include "configloader.h"
#include "envloader.h"
#include "guihelpers.h"
#include "handleqvdclienturi.h"
#include "helpers/pathtools.h"
#include "mainwindow.h"
#ifdef Q_OS_MACOS
#include <QTimer>
#include "backends/xserverlauncher.h"
#include "macdock.h"
#endif
#include "qvdapi.h"
#include "qvdclient.h"
#include "qvdconnectionparameters.h"

#if defined(Q_OS_LINUX)
const QStringList TRANSLATION_DIRS{"i18n", "/usr/share/QVD_Client/i18n", "/usr/lib/qvd/share/QVD_Client/i18n", "i18n"};
#elif defined(Q_OS_WIN)
const QStringList TRANSLATION_DIRS{"translations", "C:/Program Files/QVDProject/QVD_Client/translations"};
#elif defined(Q_OS_MACOS)
// El directorio dentro de la .app (Contents/Resources/i18n) se añade en loadTranslations().
const QStringList TRANSLATION_DIRS{"i18n"};
#endif

// Implementation of helpers is after all includes and global variables

#ifdef Q_OS_UNIX
// SIGTERM/SIGINT/SIGHUP en la GUI: el manejador solo escribe en un pipe (seguro en señales) y el
// cierre se hace en el hilo principal: cortar la sesion y salir del bucle de eventos, de modo que
// aboutToQuit pare el PulseAudio propio. Una segunda señal mata el proceso como antes (SA_RESETHAND).
static int g_gui_term_pipe[2] = {-1, -1};

static void guiTermHandler(int sig) {
    const char c = static_cast<char>(sig);
    ssize_t r = write(g_gui_term_pipe[1], &c, 1);
    (void)r;
}

static void installGuiTermHandler(QApplication &a, MainWindow &w) {
    if (pipe(g_gui_term_pipe) != 0)
        return;
    fcntl(g_gui_term_pipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(g_gui_term_pipe[1], F_SETFD, FD_CLOEXEC);
    auto *notifier = new QSocketNotifier(g_gui_term_pipe[0], QSocketNotifier::Read, &a);
    QObject::connect(notifier, &QSocketNotifier::activated, &a, [notifier, &a, &w]() {
        char c = 0;
        if (read(g_gui_term_pipe[0], &c, 1) != 1)
            return;
        notifier->setEnabled(false);
        qInfo() << "Signal" << static_cast<int>(c) << "received, closing the session";
        w.cancelButtonClicked();
        a.quit();
    });
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = guiTermHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
}
#endif

#ifdef Q_OS_MACX
// La app lleva su propio servidor X (Contents/Helpers/QVD X Server.app), que el cliente arranca y
// para con cada sesion (XServerLauncher), de modo que ya no hace falta DISPLAY ni XQuartz.
// Solo si el bundle se hizo sin servidor propio se busca un X ya en marcha.
bool checkMacXQuartz() {
    const QString bundled = QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../Helpers/QVD X Server.app/Contents/MacOS/X11.bin");
    if (QFileInfo(bundled).isExecutable()) {
        qInfo() << "Running on MacOS with the bundled X server" << bundled;
        return false;
    }
    if (!qEnvironmentVariableIsEmpty("DISPLAY") || QFileInfo::exists("/tmp/.X11-unix/X0")) {
        qInfo() << "Running on MacOS without bundled X server, using the one running (DISPLAY =" << qgetenv("DISPLAY") << ")";
        return false;
    }
    qWarning() << "Running on MacOS without bundled X server and no X server is running";
    QMessageBox msgbox;
    msgbox.setWindowTitle("QVD Client");
    msgbox.setText(QObject::tr("This QVD Client has no bundled X server and XQuartz is not running.\nClick Ok to go to the XQuartz website to download it."));
    msgbox.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    QMessageBox::StandardButton selection = static_cast<QMessageBox::StandardButton>(msgbox.exec());
    qDebug() << "Selection made: " << selection;
    if (selection == QMessageBox::StandardButton::Ok) {
        QDesktopServices::openUrl(QString("https://www.xquartz.org"));
        exit(0);
    }
    exit(1);
    return true;
}
#endif

void setupAndShowMainWindow(MainWindow &w, QVDConnectionParameters *params, const CommandLineParser::MiscParameters &misc_params) {
    w.setConnectionParms(params);
    w.setMiscParameters(misc_params);
    w.show();
}

#ifdef Q_OS_MACOS
#include <mach-o/dyld.h>
#include <limits.h>
#include <stdlib.h>
// Dentro de una .app, apunta Qt a Contents/PlugIns ANTES de que nada toque
// QLibraryInfo/QCoreApplication (la QApplication aun no existe y
// applicationDirPath() no sirve). Sin esto Qt falla con "could not load the
// Qt platform plugin cocoa in ''" (#138).
static void setBundlePluginPath() {
    char exe[PATH_MAX], real[PATH_MAX];
    uint32_t size = sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) != 0 || !realpath(exe, real)) {
        return;
    }
    QString plugins = QFileInfo(QString::fromLocal8Bit(real)).absolutePath() + "/../PlugIns";
    if (QFileInfo(plugins).isDir()) {
        qputenv("QT_PLUGIN_PATH", QDir::cleanPath(plugins).toLocal8Bit());
    }
}
#endif

int main(int argc, char *argv[]) {
#ifdef Q_OS_MACOS
    setBundlePluginPath();
#endif
    // Must run before setupLogging(): PathTools::getLogDir() relies on
    // QStandardPaths, which resolves against these org/app identifiers.
    // Organization renamed from "Qindel" to "QVDProject" (qvd-client-qt#79,
    // qvd-client-qt#102): mirrors the umbrella-project naming used by e.g.
    // Qt Creator ("QtProject", not "The Qt Company") -- room for future
    // QVD-related tools to share config infrastructure, distinct from the
    // vendor name. Deliberately NOT calling setOrganizationDomain(): on
    // macOS/iOS the domain takes precedence over organizationName for the
    // QSettings path (CFPreferences uses reverse-DNS), so setting it to
    // "qindel.com" here would make macOS resolve to a different identity
    // ("qindel.com") than Linux/Windows ("QVDProject") -- exactly the kind
    // of cross-platform inconsistency this rename is meant to remove.
    // Nothing else in this repo reads organizationDomain().
    QCoreApplication::setOrganizationName("QVDProject");
    QCoreApplication::setApplicationName("QVD_Client");
    QCoreApplication::setApplicationVersion(QStringLiteral(QVD_VERSION_FULL));
#ifndef Q_OS_MACOS
    // Force ini file usage on Windows (original intent of this call, see
    // git history: "Force usage of ini file on Windows") instead of the
    // Registry. Was previously applied unconditionally, which meant macOS
    // also lost QSettings::NativeFormat and saved its connection settings
    // as a Linux/XDG-style .ini instead of ~/Library/Preferences/*.plist
    // (qvd-client-qt#79 Bug 1).
    //
    // Kept forced on Linux too, NOT left to NativeFormat: verified in this
    // repo's own Linux build that NativeFormat's *default* UserScope file
    // is QVD_Client.conf, not QVD_Client.ini -- a real filename/behavior
    // change existing Linux deployments (see #102) rely
    // on. Only macOS is carved out here.
    QSettings::setDefaultFormat(QSettings::Format::IniFormat);
#endif

    setupLogging();
    QTextStream out_stream(stdout, QIODevice::WriteOnly);
    QTextStream err_stream(stderr, QIODevice::WriteOnly);

    logMaskedCommandLine(argc, argv);

    qInfo() << "Client started";
#ifdef QT_NO_DEBUG_OUTPUT
    qInfo() << "Debug output disabled at compile time";
#endif
    qRegisterMetaType<QVDConnectionParameters::ConnectionSpeed>();
    qSetMessagePattern("[%{type}] (%{file}:%{line}) %{message}");
    bool forced_offscreen = false;
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACX)
    // QApplication's constructor connects to the X server (xcb platform
    // plugin) and aborts if it can't -- before we ever get to check
    // whether the request was something headless like --help-all,
    // --list-vms or --connect-to-vm (issue #112). Thin clients are
    // routinely administered over plain SSH with no DISPLAY, so force the
    // offscreen platform in that case instead of crashing. Only when the
    // caller hasn't already picked a platform themselves (QT_QPA_PLATFORM
    // set) -- an explicit choice there is left alone either way.
    if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") &&
        qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        forced_offscreen = true;
    }
#endif
    QApplication a(argc, argv);
#ifdef Q_OS_MACOS
    macDisableAppNap();
#endif

    // Install the translator before anything that builds user-facing
    // strings -- CommandLineParser::getInstance() below constructs its
    // singleton (and all its _t()-translated option descriptions/help
    // text) on first call and caches it for the process lifetime. Loading
    // translations after that point (as before) meant --help/--help-all
    // and the CLI option descriptions were always in English regardless
    // of QLocale, no matter the system's language (qvd-client-qt#113
    // follow-up).
    QTranslator translator;
    bool translation_loaded = loadTranslations(translator, &a);
    if (!translation_loaded) {
        qWarning() << "Failed to load translation for" << QLocale();
    }

    QVDConnectionParameters *params = ConfigLoader::loadConnectionParameters();
    qDebug() << "Loaded connection parameters (after ini):" << *params;
    // Load environment variables (override ini, but can be overridden by CLI)
    EnvLoader::loadEnv(params);
    qDebug() << "Loaded connection parameters (after env):" << *params;

    // If only one argument and it's a qvdclient:// URI, use it and skip CLI
    int uriExitCode = handleQvdClientUriIfPresent(argc, argv, params);
    if (uriExitCode >= 0) {
        qDebug() << "main(): handleQvdClientUriIfPresent returned exit code:" << uriExitCode;
        return uriExitCode;
    }

    NXErrorCommandData nxerr;
    CommandLineParser::MiscParameters misc_params;
    auto &parser = CommandLineParser::getInstance();
    int retval = CommandLineParser::CommandLineOk;
    retval = handleCommandLine(params, nxerr, misc_params, parser);
    qDebug() << "Params after parsing command line parameters:" << *params;
    QMap<QMessageBox::Button, Action> button_action_map;
    if (nxerr.isComplete()) {
        if (forced_offscreen) {
            // This path shows a real modal dialog for the user to click
            // (nxagent's reconnect/disconnect prompt) -- forcing offscreen
            // would make it wait forever for an interaction nobody can
            // give it. Fail loudly instead of hanging silently.
            err_stream << "Error: no DISPLAY available, cannot show the connection dialog." << Qt::endl;
            err_stream.flush();
            return 1;
        }
        handleNxError(nxerr, button_action_map);
        return 0;
    }
#ifdef Q_OS_MACOS
    // Before checkMacXQuartz(): these never need an X server
    if (retval == CommandLineParser::CommandLineRegisterUsbService) {
        QString error;
        const auto status = QvdUsbService::registerService(&error);
        out_stream << "USB service: " << QvdUsbService::statusName(status) << Qt::endl;
        if (status == QvdUsbService::Status::RequiresApproval) {
            out_stream << "Allow QVD_Client in System Settings > General > Login Items" << Qt::endl;
            return 2;
        }
        if (status != QvdUsbService::Status::Enabled) {
            err_stream << "USB service could not be registered: " << error << Qt::endl;
            return 1;
        }
        return 0;
    }
    if (retval == CommandLineParser::CommandLineUnregisterUsbService) {
        QString error;
        const bool ok = QvdUsbService::unregisterService(&error);
        out_stream << "USB service: " << QvdUsbService::statusName(QvdUsbService::status()) << Qt::endl;
        if (!ok) {
            err_stream << "USB service could not be unregistered: " << error << Qt::endl;
        }
        return ok ? 0 : 1;
    }
#endif
#ifdef Q_OS_MACX
    if (checkMacXQuartz())
        return 0;
#endif
    switch (retval) {
        case CommandLineParser::CommandLineOk:
            break;
        case CommandLineParser::CommandLineError:
            err_stream << parser.getError() << Qt::endl;
            err_stream.flush();
            qDebug() << "Exit: command line parse error";
            return 1;
        case CommandLineParser::CommandLineHelpRequested:
            out_stream << parser.getHelp();
            out_stream.flush();
            qDebug() << "Exit: help command";
            return 0;
        case CommandLineParser::CommandLineHelpAllRequested:
            out_stream << parser.getHelp();
            out_stream.flush();
            qDebug() << "Exit: help command";
            return 0;
        case CommandLineParser::CommandLineVersionRequested:
            out_stream << QCoreApplication::applicationVersion() << Qt::endl;
            qDebug() << "Exit: version command";
            return 0;
        case CommandLineParser::CommandLineListVMs:
            qDebug() << "ListVMs with parameters:" << *params;
            return runListVMs(params);
        case CommandLineParser::CommandLineListApplications:
            qDebug() << "ListApplications with parameters:" << *params;
            return runListApplications(params);
        case CommandLineParser::CommandLineConnectToVM:
            qDebug() << "ConnectToVM with parameters:" << *params;
            return runConnectToVM(params);
        case CommandLineParser::CommandLinePing:
            qDebug() << "Ping with parameters:" << *params;
            return runPing(params);
        case CommandLineParser::CommandLineStopVm:
            qDebug() << "StopVm with parameters:" << *params;
            return runStopVm(params);
        case CommandLineParser::CommandLineAuthenticateUser:
            qDebug() << "AuthenticateUser with parameters:" << *params;
            return runAuthenticateUser(params);
        case CommandLineParser::CommandLineCreateAuthToken:
            qDebug() << "CreateAuthToken with parameters:" << *params;
            return runCreateAuthToken(params);
        case CommandLineParser::CommandLineRegisterUsbService:
        case CommandLineParser::CommandLineUnregisterUsbService:
            break;  // handled above (macOS only)
    }
    if (forced_offscreen) {
        // Fell through to the interactive GUI (no CLI operation matched)
        // with no real DISPLAY -- showing it under the offscreen platform
        // would just hang a.exec() forever with nothing visible to
        // anyone. Fail loudly instead (issue #112).
        err_stream << "Error: no DISPLAY available. Use a headless option "
                       "(--help-all, --list-vms, --connect-to-vm, ...) or run with a graphical session."
                    << Qt::endl;
        err_stream.flush();
        return 1;
    }
    MainWindow w;
    qDebug() << "Params before showing window, parameters:" << *params;

    setupAndShowMainWindow(w, params, misc_params);
#ifdef Q_OS_MACOS
    // Clic en el icono de QVD con una sesion abierta: traer al frente el servidor X de la sesion y
    // restaurar sus ventanas minimizadas (el Dock del servidor X no se ve; la cara de la app es QVD).
    // El manejador de "reabrir" se instala con el bucle ya en marcha (AppKit instala el suyo antes).
    QTimer::singleShot(1000, &a, []() {
        macInstallDockReopenHandler([]() { XServerLauncher::raiseActiveSession(); });
    });
    // Lo mismo al activar QVD con Cmd+Tab (o al mostrarla tras Cmd+H en la sesion): sin esto la
    // sesion minimizada u oculta solo volvia con el clic en el Dock. Sin sesion no hace nada.
    // Sin sesion, la ventana principal si esta minimizada (durante la sesion esta oculta).
    QObject::connect(&a, &QGuiApplication::applicationStateChanged, &a, [&w](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive)
            return;
        if (w.isVisible() && w.isMinimized())
            w.bringToFront();
        XServerLauncher::raiseActiveSession();
    });
#endif
#ifdef Q_OS_UNIX
    installGuiTermHandler(a, w);
#endif
    return a.exec();
}
