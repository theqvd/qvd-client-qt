

#include "commandlineparser.h"

#include <QFile>
#include <QSet>
#include <QMetaEnum>
#include <QSettings>

#include "credentialprovider.h"
#include "nxerrorcommanddata.h"
#include "usbip/usbdevice.h"

#define _t(s) (QCoreApplication::translate("CommandLineParser", s))

// Command option names as constants
namespace {
const QString OPT_EXPERIMENTAL = "experimental";
const QString OPT_DIALOG = "dialog";
const QString OPT_CAPTION = "caption";
const QString OPT_WINDOW = "window";
const QString OPT_MESSAGE = "message";
const QString OPT_LOCAL = "local";
const QString OPT_PARENT = "parent";
const QString OPT_DISPLAY = "display";
const QString OPT_LIST_VMS = "list-vms";
const QString OPT_CONNECT_TO_VM = "connect-to-vm";
const QString OPT_STOP_VM = "stop-vm";
const QString OPT_PING = "ping";
const QString OPT_AUTHENTICATE_USER = "authenticate-user";
const QString OPT_LIST_APPLICATIONS = "list-applications";
const QString OPT_CREATE_AUTH_TOKEN = "create-auth-token";
const QString OPT_REGISTER_USB_SERVICE = "register-usb-service";
const QString OPT_UNREGISTER_USB_SERVICE = "unregister-usb-service";
}  // namespace

CommandLineParser::CommandLineParser() {
    m_qparser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);

    // Auto-generate options from QVDConnectionParameters metadata
    const auto &metaMap = QVDConnectionParameters::parameterMeta();
    for (const auto &meta : metaMap) {
        QString cliName = meta.cliName;
        if (cliName.isEmpty()) continue;
        QString help = meta.help;
        QString valueName;
        switch (meta.type) {
            case QVariant::Bool:
                // For bool, treat as flag (no valueName)
                break;
            case QVariant::Int:
            case QVariant::UInt:
            case QVariant::String:
            case QVariant::StringList:
            case QVariant::Size:
            case QVariant::List:
                valueName = meta.key;
                break;
            default:
                valueName = meta.key;
        }
        QCommandLineOption opt(cliName, help, valueName);
        m_qparser.addOption(opt);
    }

    // Add legacy/extra options
    addOption(OPT_EXPERIMENTAL, _t("Enable experimental features"));
    // Internal use only: nxagent relaunches QVD_Client with these flags to
    // show its own reconnect/error dialogs. Not meant to be used directly.
    addOption(OPT_DIALOG, _t("[internal, used by nxagent] Dialog - type"), "dialog type");
    addOption(OPT_CAPTION, _t("[internal, used by nxagent] Dialog - caption"), "caption");
    addOption(OPT_WINDOW, _t("[internal, used by nxagent] Dialog - window ID"), "window");
    addOption(OPT_MESSAGE, _t("[internal, used by nxagent] Dialog - message"), "message");
    addOption(OPT_LOCAL, _t("[internal, used by nxagent] Dialog - Proxy mode is used (ignored)"), "0 or 1");
    addOption(OPT_PARENT, _t("[internal, used by nxagent] Dialog - nagent's PID"), "pid");
    addOption(OPT_DISPLAY, _t("[internal, used by nxagent] Dialog - X11 display"), "display");

    // Add --list-vms option (commandline only)
    QCommandLineOption listVmsOpt(OPT_LIST_VMS, "This option authenticates the user and returns the list of VMs for the user, and exits afterwards. Example output: [ { \"is_application\":0, \"name\":\"user_vm\", \"state\":\"running\", \"id\":10000, \"blocked\":0, \"protocol\":\"nx\" } ]");
    m_qparser.addOption(listVmsOpt);

    // Add --list-applications option (commandline only)
    QCommandLineOption listApplicationsOpt(OPT_LIST_APPLICATIONS, "List applications available for the user (requires -username, --password, --host)");
    m_qparser.addOption(listApplicationsOpt);

    // Add --connect-to-vm option (commandline only)
    QCommandLineOption connectToVmOpt(OPT_CONNECT_TO_VM, "Connects to the specified VM. Endpoint /qvd/connect_to_vm to the specified VM, requires the use of the --vm-id option and --vm-protocol option (it uses nx if vm-protocol is not specified)");
    m_qparser.addOption(connectToVmOpt);

    // Add --ping option (commandline only)
    QCommandLineOption pingOpt(OPT_PING, "Invokes the /qvd/ping endpoint used to run a healthcheck");
    m_qparser.addOption(pingOpt);

    // Add --stop-vm option (commandline only)
    QCommandLineOption stopVmOpt(OPT_STOP_VM, "Stop the specified VM (requires --vm-id, --username, --password, --host)");
    m_qparser.addOption(stopVmOpt);

    // Add --authenticate-user option (commandline only)
    QCommandLineOption authenticateUserOpt(OPT_AUTHENTICATE_USER, "Only authenticates the user, can be seen as a ping with authentication (requires --username, --password, --host)");
    m_qparser.addOption(authenticateUserOpt);

    QCommandLineOption createAuthTokenOpt(OPT_CREATE_AUTH_TOKEN, "Creates an authentication token for the user (requires --username, --password, --host)");
    m_qparser.addOption(createAuthTokenOpt);

#ifdef Q_OS_MACOS
    // USB service qvd-usbipd (#141): registered with SMAppService. The client
    // registers it when USB redirection is enabled; these are for scripts
    // (the Homebrew cask unregisters it before removing the app).
    addOption(OPT_REGISTER_USB_SERVICE,
              _t("Register the USB redirection service and exit (it still has to be allowed in System Settings > "
                 "General > Login Items)"));
    addOption(OPT_UNREGISTER_USB_SERVICE,
              _t("Unregister the USB redirection service and exit (run it before removing the application)"));
#endif

    m_qparser.addHelpOption();
    m_qparser.addVersionOption();
}

QString CommandLineParser::getConnectionTypes() const {
    // TODO: QVDConnectionParameters::ConnectionSpeed could be a Qt enum
    return "modem, isdn, adsl, wan, lan";
}

CommandLineParser::Result CommandLineParser::parse(
    QVDConnectionParameters *params, NXErrorCommandData &nxerr,
    MiscParameters &misc_params) {
    // ...existing code...
    const auto &metaMap = QVDConnectionParameters::parameterMeta();
    // Parse arguments
    // Las opciones booleanas son banderas para QCommandLineParser, pero la ayuda documenta "--opcion [true|false]":
    // "--opcion true" equivale a la bandera sola y "--opcion false" a no ponerla (y fija el valor a false).
    QStringList args = QCoreApplication::arguments();
    QSet<QString> bool_false;
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == "--") break;
        if (!args[i].startsWith('-')) continue;
        const QString name = args[i].mid(args[i].startsWith("--") ? 2 : 1);
        for (const auto &meta : metaMap) {
            if (meta.type != QVariant::Bool || meta.cliName != name) continue;
            if (i + 1 < args.size()) {
                const QString next = args[i + 1].toLower();
                if (next == "true" || next == "false") {
                    if (next == "false") {
                        bool_false.insert(name);
                        args.removeAt(i);  // la bandera y su "false"
                        args.removeAt(i);
                        --i;
                    } else {
                        args.removeAt(i + 1);  // se queda la bandera
                    }
                }
            }
            break;
        }
    }
    if (!m_qparser.parse(args)) {
        setError(m_qparser.errorText());
        return Result::CommandLineError;
    }

    if (m_qparser.isSet("version"))
        return Result::CommandLineVersionRequested;

    if (m_qparser.isSet("help"))
        return Result::CommandLineHelpRequested;

    if (m_qparser.isSet("help-all"))
        return Result::CommandLineHelpAllRequested;

#ifdef Q_OS_MACOS
    if (m_qparser.isSet(OPT_REGISTER_USB_SERVICE))
        return Result::CommandLineRegisterUsbService;
    if (m_qparser.isSet(OPT_UNREGISTER_USB_SERVICE))
        return Result::CommandLineUnregisterUsbService;
#endif

    if (m_qparser.isSet(OPT_EXPERIMENTAL)) {
        qDebug() << "Experimental features enabled";
        misc_params.enableExperimentalFeatures = true;
    }

    // Set parameters from parsed options
    if (params) {
        for (const auto &meta : metaMap) {
            const QString &key = meta.key;
            const QString &cliName = meta.cliName;
            if (cliName.isEmpty()) continue;
            if (bool_false.contains(cliName)) {
                params->fromVariantMap({{key, false}});
                continue;
            }
            if (!m_qparser.isSet(cliName)) continue;
            QVariant value;
            bool meaningful = false;
            switch (meta.type) {
                case QVariant::Bool:
                    value = true;
                    meaningful = true;  // always meaningful for bool flag
                    break;
                case QVariant::Int:
                case QVariant::UInt: {
                    bool ok = false;
                    int v = m_qparser.value(cliName).toInt(&ok);
                    if (ok) {
                        value = v;
                        meaningful = true;
                    }
                    break;
                }
                case QVariant::String: {
                    QString str = m_qparser.value(cliName);
                    if (!str.isEmpty() && str != "@Invalid()") {
                        value = str;
                        meaningful = true;
                    }
                    break;
                }
                case QVariant::StringList: {
                    QStringList list = m_qparser.values(cliName);
                    if (!list.isEmpty()) {
                        value = list;
                        meaningful = true;
                    }
                    break;
                }
                case QVariant::Size: {
                    QStringList parts = m_qparser.value(cliName).split("x");
                    if (parts.size() == 2) {
                        value = QSize(parts[0].toInt(), parts[1].toInt());
                        meaningful = true;
                    }
                    break;
                }
                case QVariant::List:
                    // Not handled generically; skip for now
                    break;
                default: {
                    QString str = m_qparser.value(cliName);
                    if (!str.isEmpty() && str != "@Invalid()") {
                        value = str;
                        meaningful = true;
                    }
                }
            }
            // Special handling for enums
            if (key == QVDConnectionParameters::KEY_CONNECTION_SPEED) {
                bool ok = false;
                auto speed = QVDConnectionParameters::connectionSpeedFromString(m_qparser.value(cliName), &ok);
                if (ok) params->setConnectionSpeed(speed);
                continue;
            }
            // Special handling for shared USB devices (QList<USBDevice>)
            if (key == QVDConnectionParameters::KEY_SHARED_USB_DEVICES) {
                // Accept forms:
                //   --shared-usb-devices vid:pid
                //   --shared-usb-devices vid:pid@serial
                //   --shared-usb-devices vid:pid,vid2:pid2@serial2 (comma-separated)
                //   Repeated options accumulate.
                QList<USBDevice> devices;
                QStringList occurrences = m_qparser.values(cliName);
                if (occurrences.isEmpty()) {
                    QString single = m_qparser.value(cliName);
                    if (!single.isEmpty()) occurrences << single;
                }
                for (const QString &occ : occurrences) {
                    const QStringList specs = occ.split(',', Qt::SkipEmptyParts);
                    for (QString spec : specs) {
                        spec = spec.trimmed();
                        if (spec.isEmpty()) continue;
                        USBDevice dev = USBDevice::deserialize(spec);
                        if (!dev.isValid()) {
                            qWarning() << "Ignoring invalid shared-usb-devices entry:" << spec;
                            continue;
                        }
                        devices.append(dev);
                    }
                }
                if (!devices.isEmpty()) {
                    params->setSharedUsbDevices(devices);
                }
                continue;
            }
            if (key == QVDConnectionParameters::KEY_SHARED_USB_BUSIDS) {
                QStringList allValues = m_qparser.values(cliName);
                if (allValues.isEmpty()) {
                    QString single = m_qparser.value(cliName);
                    if (!single.isEmpty()) allValues << single;
                }
                QStringList aggregated;
                for (const QString &entry : allValues) {
                    QString norm = entry;
                    norm.replace(QRegExp("[\\s;]+"), ",");
                    const QStringList parts = norm.split(',', Qt::SkipEmptyParts);
                    for (QString p : parts) {
                        p = p.trimmed();
                        if (p.isEmpty()) continue;
                        if (!QRegExp("^[0-9][0-9A-Za-z:.-]*$").exactMatch(p)) {
                            qWarning() << "Ignoring invalid shared-usb-busid entry:" << p;
                            continue;
                        }
                        if (!aggregated.contains(p)) aggregated << p;
                    }
                }
                if (!aggregated.isEmpty()) {
                    params->setSharedUsbBusids(aggregated);
                }
                continue;
            }
            // Set value only if meaningful
            if (meaningful) {
                params->fromVariantMap({{key, value}});
            }
        }
    }

    // Handle legacy/extra options as before
    if (m_qparser.isSet(OPT_DIALOG)) {
        if (!nxerr.setTypeFromQString(m_qparser.value(OPT_DIALOG))) {
            return Result::CommandLineError;
        }
    }
    if (m_qparser.isSet(OPT_CAPTION)) {
        nxerr.Caption = m_qparser.value(OPT_CAPTION);
    }
    if (m_qparser.isSet(OPT_WINDOW)) {
        nxerr.Window = m_qparser.value(OPT_WINDOW);
    }
    if (m_qparser.isSet(OPT_MESSAGE)) {
        nxerr.Message = m_qparser.value(OPT_MESSAGE);
    }
    if (m_qparser.isSet(OPT_LOCAL)) {
        nxerr.IsLocal = m_qparser.value(OPT_LOCAL) == "1";
    }
    if (m_qparser.isSet(OPT_PARENT)) {
        nxerr.ParentPID = m_qparser.value(OPT_PARENT).toInt();
    }
    if (m_qparser.isSet(OPT_DISPLAY)) {
        nxerr.Display = m_qparser.value(OPT_DISPLAY);
    }

    // Validate required options for command options
    Result validationResult = validateCommandOptions();
    if (validationResult != Result::CommandLineOk) {
        return validationResult;
    }
    return Result::CommandLineOk;
}
// Table-driven command option validation
CommandLineParser::Result CommandLineParser::validateCommandOptions() {
    struct CmdValidation {
        QString optName;
        Result result;
        bool hasAuthorization;  // Whether this command requires (username/password) or token
        QStringList requiredKeys;
        QString errorMsg;
        std::function<bool(const QMap<QString, QString> &, QString &)> customCheck;  // returns true if valid
    };

    auto getParam = [](const QString &key) -> QString {
        QString val;
        QString cliKey = key;
        if (cliKey.contains('_')) cliKey.replace('_', '-');
        cliKey = "--" + cliKey;
        int idx = QCoreApplication::arguments().indexOf(cliKey);
        if (idx != -1 && idx + 1 < QCoreApplication::arguments().size()) val = QCoreApplication::arguments().at(idx + 1);
        if (val.isEmpty()) val = qgetenv("QVD_" + key.toUpper().toUtf8());
        if (val.isEmpty()) {
            QSettings s;
            QVariant v = s.value(key);
            if (v.isValid() && !v.isNull()) {
                if (v.type() == QVariant::Int || v.type() == QVariant::UInt || v.type() == QVariant::LongLong || v.type() == QVariant::ULongLong)
                    val = QString::number(v.toLongLong());
                else
                    val = v.toString();
            }
        }
        return val;
    };

    QList<CmdValidation> validations = {
        {OPT_PING,
         Result::CommandLinePing,
         false,  // No auth required
         {QVDConnectionParameters::KEY_HOST},
         "--ping requires --host (via CLI, .ini, or QVD_ env vars).",
         nullptr},
        {OPT_LIST_VMS,
         Result::CommandLineListVMs,
         true,  // Requires username/password or token
         {QVDConnectionParameters::KEY_HOST},
         "--list-vms requires (--username, --password | --token), and --host (via CLI, .ini, or QVD_ env vars).",
         nullptr},
        {OPT_LIST_APPLICATIONS,
         Result::CommandLineListApplications,
         true,  // Requires username/password or token
         {QVDConnectionParameters::KEY_HOST},
         "--list-applications requires (--username, --password | --token), and --host (via CLI, .ini, or QVD_ env vars).",
         nullptr},
        {OPT_CONNECT_TO_VM,
         Result::CommandLineConnectToVM,
         true,  // Requires username/password or token
         {QVDConnectionParameters::KEY_HOST, QVDConnectionParameters::KEY_VM_ID, QVDConnectionParameters::KEY_VM_PROTOCOL},
         "--connect-to-vm requires (--username, --password | --token), --host, --vm-id, and --vm-protocol (via CLI, .ini, or QVD_ env vars).",
         [](const QMap<QString, QString> &params, QString &err) {
             QString protoLower = params.value(QVDConnectionParameters::KEY_VM_PROTOCOL).trimmed().toLower();
             if (protoLower != "nx" && protoLower != "rdp") {
                 err = "--connect-to-vm: --vm-protocol must be either 'nx' or 'rdp'.";
                 return false;
             }
             return true;
         }},
        {OPT_STOP_VM,
         Result::CommandLineStopVm,
         true,  // Requires username/password or token
         {QVDConnectionParameters::KEY_HOST, QVDConnectionParameters::KEY_VM_ID},
         "--stop-vm requires (--username, --password | --token), --host, and --vm-id (via CLI, .ini, or QVD_ env vars).",
         nullptr},
        {OPT_AUTHENTICATE_USER,
         Result::CommandLineAuthenticateUser,
         true,  // Requires username/password or token
         {QVDConnectionParameters::KEY_HOST},
         "--authenticate-user requires (--username, --password | --token) and --host (via CLI, .ini, or QVD_ env vars)",
         nullptr},
        {OPT_CREATE_AUTH_TOKEN,
         Result::CommandLineCreateAuthToken,
         false,  // Only username/password/host required, explicitly listed below
         {QVDConnectionParameters::KEY_USERNAME,
          QVDConnectionParameters::KEY_PASSWORD,
          QVDConnectionParameters::KEY_HOST},
         "--create-auth-token requires --username, --password, and --host (via CLI, .ini, or QVD_ env vars).",
         nullptr}};
    // Check for mutually exclusive options
    int setCount = 0;
    QStringList setOptions;
    for (const auto &v : validations) {
        if (m_qparser.isSet(v.optName)) {
            setCount++;
            setOptions << v.optName;
        }
    }
    if (setCount > 1) {
        QStringList allOptNames;
        for (const auto &v : validations) allOptNames << v.optName;
        setError(QString("Error: Only one of the following options can be used at a time: %1. You specified: %2")
                     .arg(allOptNames.join(", "))
                     .arg(setOptions.join(", ")));
        return Result::CommandLineError;
    }

    for (const auto &v : validations) {
        if (m_qparser.isSet(v.optName)) {
            QMap<QString, QString> paramVals;
            bool missing = false;
            for (const auto &key : v.requiredKeys) {
                QString val = getParam(key);
                paramVals[key] = val;
                if (val.isEmpty()) missing = true;
            }
            // Authorization validation
            if (v.hasAuthorization) {
                QString username = getParam("username");
                QString password = getParam("password");
                QString token = getParam("token");
                bool hasUserPass = !username.isEmpty() && !password.isEmpty();
                bool hasToken = !token.isEmpty();
                if (!hasUserPass && !hasToken) {
                    setError(QString("Error: This command requires either --username and --password, or --token. If all three are present, username and password take precedence."));
                    return Result::CommandLineError;
                }
            }
            if (missing) {
                setError(v.errorMsg);
                return Result::CommandLineError;
            }
            if (v.customCheck) {
                QString customErr;
                if (!v.customCheck(paramVals, customErr)) {
                    setError(customErr);
                    return Result::CommandLineError;
                }
            }
            return v.result;
        }
    }
    return Result::CommandLineOk;
}

QCommandLineOption CommandLineParser::addOption(const QString &name,
                                                const QString &description,
                                                QString valuename) {
    QCommandLineOption ret(name, description, valuename);
    m_qparser.addOption(ret);
    return ret;
}

// For ini/log file location
// (already included at top)

const QString CommandLineParser::getHelp() const {
    QString help = R"HELP(
QVD_Client - QVD Client

SYNOPSIS:

  # Launches the GUI interface
  QVD_Client
  # Launch with command line parameters
  QVD_Client [--host qvdhost|--username qvduser|--password qvdpass|...]
  # Launch with qvdclienturi
  QVD_Client qvdclient://<username>:<password>@<host>:<port>/

)HELP";

    help += R"HELP(

DESCRIPTION:

  QVD_Client is a Qt-based client for QVD virtual desktop infrastructure.

  Parameter priority (highest wins):
    1. Command line options, or qvdclient:// URI if that's the only argument
       (these two are mutually exclusive: a URI as the sole argument is used
       on its own and no other command line options are parsed)
    2. Environment variables
    3. .ini file

)HELP";
    // Show .ini and log file locations
    QString iniFile = QSettings().fileName();
    extern QFile qvd_log_file;
    QString logFile = qvd_log_file.fileName();
    help += QString("  INI file location: %1\n").arg(iniFile);
    help += QString("  Log file location: %1\n").arg(logFile.isEmpty() ? "(not set)" : logFile);
    help += R"HELP(

  Each parameter can be set in the .ini file, as an environment variable, as a command line option, or in a qvdclient:// URI.

EXAMPLES:

  # Set password via environment variable (avoid the password in a `ps` output), and launch the client
  export QVD_PASSWORD=secret
  export QVD_USERNAME=alice
  ./QVD_Client

  # Set host and username via command line
  ./QVD_Client --host qvd.example.com --username alice

  # Use qvdclient:// URI (all options in one string). Note: like
  # --password, a password embedded in the URI is a command line argument
  # and shows up in `ps` output -- prefer --token/QVD_TOKEN for scripted,
  # non-interactive use when possible.
  ./QVD_Client 'qvdclient://alice:secret@qvd.example.com:8443/fullscreen=true&audio=true&ssl_no_cert_check=true'

  # .ini file example (QVD_Client.ini):
    [Connection]
    host=qvd.example.com
    username=alice
    password=secret

  # List VMs for a user (output is a JSON array of VMs). Password via env
  # var, not --password, to avoid it showing up in `ps` output:
  export QVD_PASSWORD=secret
  ./QVD_Client --username demouser@default --host qvdhost.example.com --list-vms
  [{"blocked":false,"id":10000,"is_application":0,"name":"lxc_linux","protocol":"nx","state":"running"}, ...]

  # Create an authentication token for a user:
  export QVD_PASSWORD=secret
  ./QVD_Client --username demouser@default --host qvdhost.example.com --create-auth-token --ssl-no-cert-check
  {"auth_params_id":10000,"auth_token":"YOUR_TOKEN_HERE"}

  # Connect to a VM using a bearer token (all options in a URI):
  ./QVD_Client 'qvdclient://qvdhost.example.com/?vm_id=10002&vm_protocol=rdp&ssl_no_cert_check=true&token=YOUR_TOKEN_HERE'

  # Authenticate user with a bearer token:
  ./QVD_Client --token "YOUR_TOKEN_HERE" --host qvdhost.example.com --authenticate-user --ssl-no-cert-check
  SSL errors occurred, auto-accepting due to --ssl-no-cert-check or --ssl-save-cert:
    The certificate is self-signed, and untrusted
  {"login":"demouser"}

  # Ping the QVD server (healthcheck):
  ./QVD_Client --host qvdhost.example.com --ping --ssl-no-cert-check
  I am alive!

  # Connect to a VM using RDP (note: when using --connect-to-vm, you must provide --vm-id and --vm-protocol manually, list-vms in this case is not invoked so no protocol info for the vm exists):
  export QVD_PASSWORD=secret
  ./QVD_Client --username demouser@default --host qvdhost.example.com  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check

  # Connect to a VM using NX (requires --vm-protocol):
  export QVD_PASSWORD=secret
  ./QVD_Client --username demouser@default --host qvdhost.example.com  --connect-to-vm --vm-id 10000 --vm-protocol nx

  # Connect to a VM using more than one shared_folder with command line, uri and env var parameters passing
  ./QVD_Client --username demouser@default  --host qvdhost.example.com  --connect-to-vm --vm-id 10002 --vm-protocol rdp --ssl-no-cert-check --shared-folders $HOME/tmp/shared --shared-folders $HOME/tmp/shared2
  ./QVD_Client 'qvdclient://qvdhost.example.com/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true&shared_folders='$HOME'/tmp/shared&shared_folders='$HOME'/tmp/shared2'
  QVD_SHARED_FOLDERS=$HOME/shared:$HOME/shared2 ./QVD_Client 'qvdclient://qvdhost.example.com/?vm_id=10000&vm_protocol=nx&username=demouser@default&ssl_no_cert_check=true'

    # Share specific USB devices (vendor:product hex, optional @serial). Forms accepted:
    #   Repeated options, comma list, or mix. Serial is optional.
    ./QVD_Client --shared-usb-devices 047f:c056 --shared-usb-devices 27c6:633c
    ./QVD_Client --shared-usb-devices 047f:c056,27c6:633c
    ./QVD_Client --shared-usb-devices 047f:c056@ABCDEF123456 --shared-usb-devices 27c6:633c
    # In qvdclient URI (repeat param):
    ./QVD_Client 'qvdclient://host/?shared_usb_devices=047f:c056&shared_usb_devices=27c6:633c'
        # Environment variable (comma, separated)
        #   QVD_SHARED_USB_DEVICES=047f:c056,27c6:633c@ABCDEF123456 QVD_Client --usb-forwarding --host host --username user --password pass

    # Share by raw sysfs bus IDs (no VID:PID needed); useful when device path known:
    ./QVD_Client --shared-usb-busids 3-6.1.3.1 --shared-usb-busids 2-4.4.3
    ./QVD_Client --shared-usb-busids 3-6.1.3.1,2-4.4.3
    # Environment variable variant:
    QVD_SHARED_USB_BUSIDS="3-6.1.3.1 2-4.4.3" ./QVD_Client --usb-forwarding

EXIT STATUS

  The exit status is:
    0  if the operation completed successfully
    1  if there was a general error (e.g., invalid parameters, authentication failure, VM not found)
    2  if there was a socket or network error
    3  if the connection was aborted due to SSL certificate errors


OPTIONS:

)HELP";

    // Insert the full QCommandLineParser help (options listing) here
    QString parserHelp = m_qparser.helpText();
    help += parserHelp.trimmed();

    help += R"HELP(

OPTIONS SYNTAX

  This is the exact syntax for each options depending if you specify it in the .ini, command line, qvdclient uri or environment variable:


)HELP";

    const auto &metaMap = QVDConnectionParameters::parameterMeta();
    for (const auto &meta : metaMap) {
        QString typeHint;
        QString iniFormat, envFormat, cliFormat, uriFormat;
        switch (meta.type) {
            case QVariant::Bool:
                typeHint = "[true|false]";
                iniFormat = QString("%1=%2").arg(meta.key, typeHint);
                envFormat = meta.envVar.isEmpty() ? QString() : QString("%1=%2").arg(meta.envVar, typeHint);
                cliFormat = meta.cliName.isEmpty() ? QString() : QString("--%1 %2").arg(meta.cliName, typeHint);
                uriFormat = QString("%1=%2").arg(meta.key, typeHint);
                break;
            case QVariant::Int:
            case QVariant::UInt:
                // connection_speed is declared as QVariant::Int (see
                // genParameterMeta in qvdconnectionparameters.cpp) but only
                // accepts the keyword form (modem/isdn/adsl/wan/lan/local),
                // not a raw integer -- document the format actually
                // accepted (qvd-client-qt#112 follow-up).
                if (meta.key == QVDConnectionParameters::KEY_CONNECTION_SPEED) {
                    typeHint = "[modem|isdn|adsl|wan|lan|local]";
                } else {
                    typeHint = "<int>";
                }
                iniFormat = QString("%1=%2").arg(meta.key, typeHint);
                envFormat = meta.envVar.isEmpty() ? QString() : QString("%1=%2").arg(meta.envVar, typeHint);
                cliFormat = meta.cliName.isEmpty() ? QString() : QString("--%1 %2").arg(meta.cliName, typeHint);
                uriFormat = QString("%1=%2").arg(meta.key, typeHint);
                break;
            case QVariant::String:
                typeHint = "<string>";
                iniFormat = QString("%1=%2").arg(meta.key, typeHint);
                envFormat = meta.envVar.isEmpty() ? QString() : QString("%1=%2").arg(meta.envVar, typeHint);
                cliFormat = meta.cliName.isEmpty() ? QString() : QString("--%1 %2").arg(meta.cliName, typeHint);
                uriFormat = QString("%1=%2").arg(meta.key, typeHint);
                break;
            case QVariant::StringList:
                typeHint = "<val1> <val2> ...";
                // .ini: comma-separated, env: colon-separated, cli: repeated, uri: repeated
                iniFormat = QString("%1=val1, val2, ...").arg(meta.key);
                envFormat = meta.envVar.isEmpty() ? QString() : QString("%1=val1:val2:...").arg(meta.envVar);
                cliFormat = meta.cliName.isEmpty() ? QString() : QString("--%1 val1 --%1 val2 ...").arg(meta.cliName);
                uriFormat = QString("%1=val1&%1=val2 ...").arg(meta.key);
                break;
            case QVariant::Size:
                typeHint = "<width>x<height>";
                // .ini is read via QSettings, which only parses its own native
                // serialization for non-string types ("@Size(width height)");
                // a plain "WxH" string is stored as QString and silently fails
                // to convert to QSize (see qvd-client-qt#100). CLI/env/URI all
                // go through explicit "WxH" parsing in this file and are fine.
                iniFormat = QString("%1=@Size(width height)").arg(meta.key);
                envFormat = meta.envVar.isEmpty() ? QString() : QString("%1=%2").arg(meta.envVar, typeHint);
                cliFormat = meta.cliName.isEmpty() ? QString() : QString("--%1 %2").arg(meta.cliName, typeHint);
                uriFormat = QString("%1=%2").arg(meta.key, typeHint);
                break;
            default:
                typeHint = "";
                iniFormat = QString("%1").arg(meta.key);
                envFormat = meta.envVar.isEmpty() ? QString() : QString("%1").arg(meta.envVar);
                cliFormat = meta.cliName.isEmpty() ? QString() : QString("--%1").arg(meta.cliName);
                uriFormat = QString("%1").arg(meta.key);
        }
        help += QString("  - %1: %2\n").arg(meta.key, meta.help);
        help += QString("      .ini: %1\n").arg(iniFormat);
        if (!envFormat.isEmpty())
            help += QString("      env: %1\n").arg(envFormat);
        if (!cliFormat.isEmpty())
            help += QString("      cli: %1\n").arg(cliFormat);
        help += QString("      uri: %1\n").arg(uriFormat);
        help += "\n";
    }

    // Additional settings groups (non command-line direct options)
    help += R"HELP(

.INI-ONLY SETTINGS (GUI / INTERNAL)

These settings do not have command-line / environment / URI forms. They live in groups inside the INI file and tune UI / auxiliary behaviour.

  Group [UI]
    - settingsTabVisible: Show/hide the Settings tab in the main window. Default is true. (group: UI)
        .ini: settingsTabVisible=[true|false]
    - versionTabVisible: Show/hide the Version tab in the main window. Default is true. (group: UI)
        .ini: versionTabVisible=[true|false]
    - rememberPasswordVisible: Show/hide the Remember Password checkbox. Default is true. (group: UI)
        .ini: rememberPasswordVisible=[true|false]
    - restartSessionVisible: Show/hide the Restart Session button. Default is true. (group: UI)
        .ini: restartSessionVisible=[true|false]

  Group [Connection]
    - remember_password: Remember the user's password between sessions. On Windows it is stored encrypted with the user's DPAPI key and on macOS in the user's Keychain; on other platforms it is not encrypted at rest, only enable on trusted, single-user machines. Default is false. (group: Connection)
        .ini: remember_password=[true|false]
    - enable_usb_redirection: Enable USB device redirection by default. Default is false. (group: Connection)
        .ini: enable_usb_redirection=[true|false]
)HELP";

    help += CredentialProviderRegistry::instance().helpText();
    help += "\n";
    return help;
}
