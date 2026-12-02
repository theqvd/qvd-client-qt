
#include "guihelpers.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QRegExp>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QUrlQuery>
#include <Qt>
#include "helpers/pathtools.h"
#ifdef Q_OS_UNIX
#include <signal.h>
#endif

extern const QStringList TRANSLATION_DIRS;

void logMaskedCommandLine(int argc, char *argv[]) {
    QStringList args;
    for (int i = 0; i < argc; ++i) {
        args << QString::fromLocal8Bit(argv[i]);
    }
    for (int i = 0; i < args.size(); ++i) {
        // Mask --password or -p (and variants)
        if (args[i].contains("password", Qt::CaseInsensitive) || args[i] == "-p") {
            int eq = args[i].indexOf('=');
            if (eq != -1) {
                args[i] = args[i].left(eq + 1) + "********";
            } else if (i + 1 < args.size()) {
                args[i + 1] = "********";
            }
        }
        // Mask password and/or token in qvdclient:// URIs
        if (args[i].startsWith("qvdclient://", Qt::CaseInsensitive)) {
            QString uri = args[i];
            int authorityStart = QString("qvdclient://").length();
            int queryIdx = uri.indexOf('?');
            QString authority = queryIdx != -1 ? uri.mid(authorityStart, queryIdx - authorityStart) : uri.mid(authorityStart);
            QString base = queryIdx != -1 ? uri.left(queryIdx + 1) : uri;
            QString query = queryIdx != -1 ? uri.mid(queryIdx + 1) : "";

            // Mask password in authority if present
            // Format: user:pass@host or just host
            QRegExp reAuth("^([^:/@]+):([^@]+)@(.+)$");
            if (reAuth.indexIn(authority) != -1) {
                QString user = reAuth.cap(1);
                QString host = reAuth.cap(3);
                authority = QString("%1:********@%2").arg(user, host);
            }

            // Mask token in query string if present
            if (!query.isEmpty()) {
                QUrlQuery urlQuery(query);
                QList<QPair<QString, QString>> items = urlQuery.queryItems();
                for (int j = 0; j < items.size(); ++j) {
                    if (items[j].first.compare("token", Qt::CaseInsensitive) == 0) {
                        items[j].second = "********";
                    }
                }
                // Rebuild query string
                QStringList maskedItems;
                for (const auto &pair : items) {
                    maskedItems << QString("%1=%2").arg(pair.first, pair.second);
                }
                query = maskedItems.join("&");
            }

            // Rebuild the URI
            if (queryIdx != -1) {
                args[i] = QString("qvdclient://%1?%2").arg(authority, query);
            } else {
                args[i] = QString("qvdclient://%1").arg(authority);
            }
        }
    }
    qInfo() << "QVDClient invocation:" << args.join(' ');
}

#ifdef Q_OS_MACOS
// En macOS el idioma de la interfaz (Preferencias > Idioma y region > Idiomas preferidos, AppleLanguages)
// no es el de QLocale::name(), que sale de la "region" (p.ej. idioma es-ES con region Mexico y la lista
// "es-ES, en-MX" dan QLocale = en_MX y la interfaz salia en ingles). Se recorren los idiomas preferidos
// del sistema en orden: archivo exacto (es_ES, es_MX) o, si no, cualquier variante del mismo idioma.
static QStringList macTranslationCandidates(const QString &dir)
{
    QStringList candidates;
    const QStringList available = QDir(dir).entryList({"QVD_Client_*.qm"}, QDir::Files, QDir::Name);
    QStringList languages = QLocale::system().uiLanguages();
    const QString forced = qEnvironmentVariable("QVD_CLIENT_LANGUAGE");   // p.ej. de_DE: fuerza el idioma (pruebas)
    if (!forced.isEmpty()) {
        languages = QStringList{ forced };
    }
    for (QString lang : languages) {
        lang.replace('-', '_');
        const QString exact = "QVD_Client_" + lang + ".qm";
        if (available.contains(exact) && !candidates.contains(exact)) {
            candidates << exact;
        }
        const QString prefix = "QVD_Client_" + lang.section('_', 0, 0) + "_";
        for (const QString &f : available) {
            if (f.startsWith(prefix) && !candidates.contains(f)) {
                candidates << f;
                break;
            }
        }
        if (!candidates.isEmpty()) {
            break;   // el primer idioma preferido con traduccion manda
        }
    }
    return candidates;
}
#endif

bool loadTranslations(QTranslator &translator, QApplication *app) {
    bool translation_loaded = false;
    QStringList translation_dirs = TRANSLATION_DIRS;
#ifdef Q_OS_MACOS
    translation_dirs.prepend(QCoreApplication::applicationDirPath() + "/../Resources/i18n");
    qInfo() << "System UI languages:" << QLocale::system().uiLanguages() << "- system locale" << QLocale::system().name();
    for (const QString &dir : translation_dirs) {
        for (const QString &file : macTranslationCandidates(dir)) {
            if (translator.load(file, dir)) {
                qInfo() << "Loaded translation" << file << "from" << dir;
                app->installTranslator(&translator);
                return true;
            }
        }
    }
#endif
    for (QString dir : translation_dirs) {
        QString localeString = QLocale().name();
        QString translationFile = "QVD_Client_" + localeString + ".qm";
        qDebug() << "Trying to load translation for" << QLocale() << "from" << dir << "with file" << translationFile;
        if (translator.load(translationFile, dir)) {
            qInfo() << "Loaded translation for" << QLocale() << "from" << dir;
            app->installTranslator(&translator);
            translation_loaded = true;
            break;
        }
    }
    return translation_loaded;
}

CommandLineParser::Result handleCommandLine(QVDConnectionParameters *params, NXErrorCommandData &nxerr, CommandLineParser::MiscParameters &misc_params, CommandLineParser &parser) {
    return parser.parse(params, nxerr, misc_params);
}

void handleNxError(const NXErrorCommandData &nxerr, QMap<QMessageBox::StandardButton, Action> &button_action_map) {
    qInfo() << "Showing message of type " << nxerr.Type << " with title " << nxerr.Caption << ", content " << nxerr.Message;
    QMessageBox msgBox;
    msgBox.setText(nxerr.Message);
    msgBox.setWindowTitle(nxerr.Caption);
    switch (nxerr.Type) {
        case NXErrorCommandData::DialogType::Unknown:
        case NXErrorCommandData::DialogType::OK:
            msgBox.setStandardButtons(QMessageBox::Ok);
            msgBox.setIcon(QMessageBox::Information);
            button_action_map.insert(QMessageBox::Ok, Action::Terminate);
            break;
        case NXErrorCommandData::DialogType::Error:
            msgBox.setStandardButtons(QMessageBox::Ok);
            msgBox.setIcon(QMessageBox::Warning);
            button_action_map.insert(QMessageBox::Ok, Action::Terminate);
            break;
        case NXErrorCommandData::DialogType::YesNo:
            msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            msgBox.setIcon(QMessageBox::Question);
            button_action_map.insert(QMessageBox::Yes, Action::Terminate);
            break;
        case NXErrorCommandData::DialogType::YesNoSuspend:
            msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            msgBox.addButton("Suspend", QMessageBox::ApplyRole);
            msgBox.setIcon(QMessageBox::Question);
            button_action_map.insert(QMessageBox::Yes, Action::Terminate);
            button_action_map.insert(QMessageBox::NoButton, Action::Disconnect);
            break;
        case NXErrorCommandData::DialogType::Panic:
            msgBox.setStandardButtons(QMessageBox::Ok);
            msgBox.setIcon(QMessageBox::Critical);
            button_action_map.insert(QMessageBox::Ok, Action::Terminate);
            break;
        case NXErrorCommandData::DialogType::Pulldown:
            msgBox.setStandardButtons(QMessageBox::Ok);
            msgBox.setIcon(QMessageBox::Question);
            button_action_map.insert(QMessageBox::Ok, Action::Terminate);
            break;
        case NXErrorCommandData::DialogType::Quit:
            msgBox.setStandardButtons(QMessageBox::Ok);
            msgBox.setIcon(QMessageBox::Question);
            button_action_map.insert(QMessageBox::Ok, Action::Terminate);
            break;
    }
    QMessageBox::StandardButton selection = static_cast<QMessageBox::StandardButton>(msgBox.exec());
    qDebug() << "Selection made: " << selection;
    if (button_action_map.contains(selection)) {
        qDebug() << "Will execute action" << button_action_map[selection] << "on PID" << nxerr.ParentPID;
        if (nxerr.ParentPID != 0) {
#ifdef Q_OS_UNIX
            switch (button_action_map[selection]) {
                case Action::Disconnect:
                    qInfo() << "Sending SIGHUP to " << nxerr.ParentPID;
                    kill(nxerr.ParentPID, SIGHUP);
                    break;
                case Action::Terminate:
                    qInfo() << "Sending SIGTERM to " << nxerr.ParentPID;
                    kill(nxerr.ParentPID, SIGTERM);
                    break;
                default:
                    qWarning() << "No action to perform";
                    break;
            }
#else
            qWarning() << "Actions not implemented on this OS";
#endif
        } else {
            qWarning() << "Can't execute action without a PID";
        }
    }
    qDebug() << "Exit: NX message done";
    exit(0);
}
