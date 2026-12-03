#include "pathtools.h"


#include <QDir>
#include <QFile>
#include <QDebug>

#include <QStringList>
#include <QList>

#include <QCoreApplication>
#include <QStandardPaths>
#include <QFileInfo>
#include <string>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <mach-o/dyld.h>
#endif

PathTools::PathTools()
{

}

// Native per-OS app data root (org/app identity set in main.cpp before
// setupLogging() runs): ~/.local/share/QVDProject/QVD_Client on Linux,
// ~/Library/Application Support/QVDProject/QVD_Client on macOS,
// %LOCALAPPDATA%/QVDProject/QVD_Client on Windows. Keeping every path under this
// single root avoids the config/log/pulseaudio paths drifting apart per OS
// (qvd-client-qt#76, qvd-client-qt#79).
//
// PROTOTYPE (#121, portable build): if a "Data" folder sits next to the
// executable, treat this as a portable install (PortableApps.com
// convention: presence of that folder is the signal, not a separate flag
// file) and keep config/logs/pulseaudio state there instead of
// %LOCALAPPDATA% — so the whole install stays self-contained on a USB
// stick / network share and leaves nothing behind on the host machine.
// Everything else (binary discovery in findBin(), pulseaudio/usb.ids
// lookup) already prefers QCoreApplication::applicationDirPath() first, so
// this was the only path in the codebase still hardcoded to a per-machine
// location. Not yet validated end-to-end on real portable media.
//
// QCoreApplication::applicationDirPath() returns "" (and warns) while there is
// no QCoreApplication instance, and the log is opened in main() before the
// QApplication is built. In that case the portable "Data" folder was looked
// up as a relative path in the current directory, never found, and
// QVD_Client.log ended up in %LOCALAPPDATA% even in portable mode. So the
// executable directory is resolved here without depending on the instance.
static QString executableDir()
{
    if (QCoreApplication::instance()) {
        return QCoreApplication::applicationDirPath();
    }
#if defined(Q_OS_WIN)
    std::wstring buf(32768, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, &buf[0], static_cast<DWORD>(buf.size()));
    if (len > 0 && len < buf.size()) {
        return QFileInfo(QString::fromWCharArray(buf.c_str(), static_cast<int>(len))).absolutePath();
    }
#elif defined(Q_OS_MACOS)
    char exe[4096];
    uint32_t size = sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) == 0) {
        return QFileInfo(QFile::decodeName(exe)).canonicalPath();
    }
#elif defined(Q_OS_LINUX)
    const QString exe = QFile::symLinkTarget(QStringLiteral("/proc/self/exe"));
    if (!exe.isEmpty()) {
        return QFileInfo(exe).absolutePath();
    }
#endif
    return QString();
}

static QString appDataRoot()
{
    const QString exeDir = executableDir();
    QDir appDir(exeDir);
    QString portableDataDir = appDir.filePath("Data");
    if (!exeDir.isEmpty() && QFileInfo(portableDataDir).isDir()) {
        return portableDataDir;
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

QString PathTools::getLogDir()
{
    return QDir(appDataRoot()).filePath("logs");
}

QString PathTools::getPulseaudioHome()
{
    return QDir(appDataRoot()).filePath("pulseaudio");
}

QString PathTools::getPulseaudioStateDir()
{
    return QDir(appDataRoot()).filePath("pulseaudio-state");
}

QString PathTools::getNxSessionDir()
{
    QString dir = QDir(appDataRoot()).filePath("nxsession");
    QDir().mkpath(dir);
    return dir;
}

#ifdef Q_OS_WIN
QString PathTools::toNxProxyRootPath(const QString &nativePath)
{
    // nxproxy's own "-S root=..." argument parser (vendored, cygwin-linked,
    // ~2021) breaks on a bare drive letter: "root=C:/foo" is misread as two
    // separate tokens at the ':' (see qvd-client-qt#121 portable testing --
    // it fails with "Can't identify NX port in string ':/foo'", as if ":/foo"
    // were a second "host:port" positional argument). It has no trouble with
    // Cygwin's own /cygdrive/<letter>/... convention instead, which needs no
    // registry-based mount-table entry (unlike a bare POSIX path such as
    // "/tmp", which nxproxy can only resolve against whichever Cygwin
    // installation happens to be registered under
    // HKCU\SOFTWARE\Cygwin\Installations for *this* directory -- an entry
    // that is never created automatically, so a build copied/unzipped
    // anywhere new starts out broken until someone notices and works around
    // it by hand). /cygdrive/ works unconditionally, with zero setup, so we
    // use it for the one path we hand to nxproxy ourselves.
    QDir dir(nativePath);
    QString absolute = QDir::toNativeSeparators(dir.absolutePath());
    if (absolute.length() < 2 || absolute.at(1) != QLatin1Char(':')) {
        qWarning() << "toNxProxyRootPath: expected a drive-letter path, got" << absolute;
        return absolute;
    }
    QString driveLetter = absolute.left(1).toLower();
    QString rest = absolute.mid(2);
    rest.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return QStringLiteral("/cygdrive/%1%2").arg(driveLetter, rest);
}
#endif

QString PathTools::getPulseaudioModuleDir()
{
    QStringList dirs;
    QStringList filenames;

    QDir appDir( QCoreApplication::applicationDirPath() );
    addFromEnv(dirs, "QVD_PULSE_MODULES_DIR");

#ifdef Q_OS_MACOS
    dirs.append(appDir.filePath("../PlugIns/pulseaudio-modules"));
    dirs.append(appDir.filePath("../Frameworks/pulseaudio-modules"));

    filenames.append("module-cli.so");
    filenames.append("module-cli.dylib");
#endif
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    // Linux, BSD
    dirs.append(appDir.filePath("/usr/lib/qvd-pulseaudio/modules"));
    dirs.append(appDir.filePath("/usr/lib64/qvd-pulseaudio/modules"));

    filenames.append("module-cli.so");
#endif
#if defined(Q_OS_WIN)
    dirs.append(appDir.filePath("../pulseaudio"));
    filenames.append("module-cli.dll");
#endif


    return findFirstExistingDir(dirs, filenames);
}
QString PathTools::getPulseaudioBaseConfig()
{
#ifdef Q_OS_WIN

    QDir app_dir(QCoreApplication::applicationDirPath());
    qDebug() << "Trying to find default.pa under " << app_dir;

    if ( app_dir.exists("pulseaudio/default.pa") ) {
        qDebug() << "default.pa found in " << app_dir;
        return QDir::toNativeSeparators( app_dir.absoluteFilePath("pulseaudio/default.pa")  );
    }

    // Derived from the org/app identity set in main.cpp instead of a
    // hardcoded "QVD Client Qt" literal (qvd-client-qt#79 Bug 3), so this
    // install-dir search stays in sync automatically if that identity ever
    // changes again.
    const QString installSubdir = QCoreApplication::organizationName() + "/" + QCoreApplication::applicationName();
    QList<QDir> root_dirs{ QDir(qgetenv("PROGRAMFILES")), QDir(qgetenv("PROGRAMFILES(x86)")), QDir(QCoreApplication::applicationDirPath()) };
    for(auto dir : root_dirs ) {
        qDebug() << "Trying to find default.pa under " << dir;

        const QString relPath = installSubdir + "/pulseaudio/default.pa";
        if ( dir.exists(relPath) ) {
            qDebug() << "default.pa found in " << dir;
            return QDir::toNativeSeparators( dir.absoluteFilePath(relPath));
        }

    }

    qCritical() << "Failed to find default.pa";
    return "";
#else
#ifdef Q_OS_MACOS
    // macOS: el cliente genera su propio .pa (ConnectAudio::run) y arranca pulseaudio con -n: no hay default.pa
    return "";
#endif
    QDir app_dir(QCoreApplication::applicationDirPath());
    qDebug() << "Trying to find default.pa under " << app_dir;

    if ( app_dir.exists("pulseaudio/default.pa") ) {
        qDebug() << "default.pa found in " << app_dir;
        return QDir::toNativeSeparators( app_dir.absoluteFilePath("pulseaudio/default.pa")  );
    }

    QList<QDir> root_dirs{ QDir("/usr/lib/qvd/etc"), QDir(QCoreApplication::applicationDirPath()) };
    for(auto dir : root_dirs ) {
        qDebug() << "Trying to find default.pa under " << dir;

        if ( dir.exists("default.pa") ) {
            qDebug() << "default.pa found in " << dir;
            return QDir::toNativeSeparators( dir.absoluteFilePath("default.pa"));
        }
        if ( dir.exists("pulseaudio/default.pa") ) {
            qDebug() << "default.pa found in " << dir;
            return QDir::toNativeSeparators( dir.absoluteFilePath("pulseaudio/default.pa"));
        }

    }

    qCritical() << "Failed to find default.pa";
    return "";
#endif
}

QString PathTools::findBin(const QString &name, const QStringList dirs)
{
    QList<QDir> search_paths;

    qInfo() << "Searching for " << name << "in" << dirs;


#ifdef Q_OS_LINUX
    // The packages install the client in /usr/bin: if that came first, the distribution's own
    // pulseaudio (no QVD Opus patch) would hide the one in /usr/lib/qvd/bin and compressed audio
    // would not work. The private directory goes first.
    search_paths.append(QDir("/usr/lib/qvd/bin"));
#endif
    // Then, wherever our binary is
    search_paths.append(QCoreApplication::applicationDirPath());


    QDir current_dir = QDir::current();
    QDir app_dir = QDir(QCoreApplication::applicationDirPath());



#ifdef Q_OS_WIN
    // The portable build and the MSIs put nxproxy.exe (and its Cygwin DLLs)
    // under <app>\bin and the PulseAudio tools under <app>\pulseaudio, i.e.
    // directly below the application folder, which the Program Files based
    // lookup below never covers.
    search_paths.append(app_dir.filePath("bin"));
    search_paths.append(app_dir.filePath(name));
    search_paths.append(app_dir.filePath("pulseaudio"));


    // derived instead of hardcoded (qvd-client-qt#79 Bug 3).
    const QString installSubdirWin = QCoreApplication::organizationName() + "/" + QCoreApplication::applicationName();
    QStringList dirs_copy = dirs;
    dirs_copy.append(installSubdirWin);
    dirs_copy.append(installSubdirWin + "\\pulseaudio");

    dirs_copy.append("usbipd-win");

    QList<QDir> root_dirs{ QDir(qgetenv("PROGRAMFILES")), QDir(qgetenv("PROGRAMFILES(x86)")), QDir(QCoreApplication::applicationDirPath()) };

    for( auto dir : dirs_copy ) {
        for ( auto root: root_dirs ) {
            qDebug() << "Trying " << root << "/" << dir;

            if ( root.cd(dir) ) {
                qDebug() << "Found dir " << root;
                search_paths.append(root);

                qDebug() << "Trying " << root << "/bin";
                if ( root.cd("bin")) {
                    qDebug() << "Found dir " << root;
                    search_paths.append(root);
                }

            }
        }
    }
#endif
#ifdef Q_OS_MACOS
    // Portable build (#138): QVD_Client.app lleva nxproxy (y pulseaudio) dentro
    // de la propia .app, en Contents/MacOS (ya cubierto arriba) o en
    // Contents/Resources/bin. Si estamos dentro de una .app no se busca en rutas
    // fijas del sistema (Homebrew, /usr/local...), para no ejecutar un binario
    // ajeno que sombree al que va firmado dentro de la app.
    search_paths.append(app_dir.filePath("../Resources/bin"));
    const bool inside_app_bundle = app_dir.absolutePath().endsWith(".app/Contents/MacOS");
#else
    const bool inside_app_bundle = false;
#endif
#ifdef Q_OS_UNIX
  if (!inside_app_bundle) {
    search_paths.append(QDir("/usr/lib/qvd/bin"));
    search_paths.append(QDir("/usr/bin"));
    search_paths.append(QDir("/usr/local/bin"));
    search_paths.append(QDir("/bin"));
    search_paths.append(QDir("/usr/libexec/openssh"));
    search_paths.append(QDir("/usr/lib/openssh"));
    search_paths.append(QDir("/usr/lib/ssh"));

    // OSX
    search_paths.append(QDir(qgetenv("HOME") + "/qvdlibs/nx/Contents/Resources/usr/lib/qvd/bin/"));
    search_paths.append(QDir("/opt/local/bin")); // OS
    search_paths.append(QDir("/opt/homebrew/bin")); // Homebrew path over MacOS
    search_paths.append(QDir("/usr/libexec")); // OSX
  } else {
    // Dentro de la .app: si el binario no va en el bundle, solo el del sistema en /usr/libexec
    // (protegido por SIP, nadie puede poner ahi otro). Es el caso de sftp-server (carpetas
    // compartidas), que trae macOS y la app no lleva.
    search_paths.append(QDir("/usr/libexec"));
  }

    // Last resort (dev convenience: running from a build directory). Tried
    // last, and after any confined/trusted paths above, so a binary planted
    // in an attacker-influenced cwd (e.g. sftp-server, confined by AppArmor/
    // SELinux only when found at /usr/lib/qvd/bin) can't shadow the trusted
    // copy.
    search_paths.append(QDir::current());
#endif

    for( QDir path : search_paths ) {
        QString file_path = path.filePath(name);

#ifdef Q_OS_WIN
        file_path.append(".exe");
#endif
        qDebug() << "Checking for " << file_path;
        if ( QFile::exists(file_path)) {
            qInfo() << "Found at " << file_path;
            return file_path;
        }
    }

    qCritical() << "Failed to find " << name << "; looked in " << search_paths;
    return "";

}

QString PathTools::getUsbDatabase()
{
#ifdef Q_OS_LINUX
    return QString("/usr/share/hwdata/usb.ids");
#endif
#ifdef Q_OS_WIN32
    return QCoreApplication::applicationDirPath()  + "\\usb.ids";
#endif

    return "";
}


bool PathTools::addFromEnv(QStringList &list, const QString &environment)
{
    if ( qEnvironmentVariableIsSet(environment.toUtf8())) {
        QString val = qgetenv(environment.toUtf8());
        qDebug() << "Adding value from" << environment << ": '" << val << "'";
        list.append(val);
        return true;
    } else {
        qDebug() << environment << " is not set";
    }

    return false;
}

QString PathTools::findFirstExistingDir(const QStringList &paths, const QStringList &must_contain)
{
    for(auto path : paths) {
        QFileInfo fi(path);
        if (!fi.exists()) {
            qDebug() << "Testing" << fi.absoluteFilePath() << ": Doesn't exist, failed.";
            continue;
        }

        if (!fi.isDir()) {
            qDebug() << "Testing" << fi.absoluteFilePath() << ": not a directory, failed.";
            continue;
        }

        if (must_contain.isEmpty()) {
            // List is empty, so no check
            qDebug() << "Testing" << fi.absoluteFilePath() << ": Success, no file check.";
            return path;
        }

        for(auto& file : must_contain) {
            QFileInfo fi2(QDir(path).filePath(file));
            if (fi2.exists()) {
                qDebug() << "Testing" << fi2.absoluteFilePath() << ": success, file found.";
                return path;
            } else {
                qDebug() << "Testing" << fi2.absoluteFilePath() << ": failure, not found.";
            }
        }

    }

    qWarning() << "Failed to find any of" << paths << "with files" << must_contain;
    return QString();
}
