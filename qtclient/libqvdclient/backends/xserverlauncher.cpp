#include "xserverlauncher.h"

#include <QDir>
#include <QDebug>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QString>

#include "helpers/pathtools.h"

#ifdef Q_OS_MACOS
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QDataStream>
#include <QDirIterator>
#include <unistd.h>
#include <signal.h>

namespace {
XServerLauncher *s_active_launcher = nullptr;   // servidor propio en marcha (para raiseActiveSession)
const char *const XSERVER_REL = "../Helpers/QVD X Server.app/Contents/MacOS/X11.bin";
}
#endif

XServerLauncher::XServerLauncher()
{
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    // On Linux, Freebsd or Unix systems with X11  we don't launch the X Server, since it has to be already running.
    // We instead call xhost to allow NX to connect. Most distributions these days allow
    // the local user to connect, but some don't.

    auto display = qgetenv("DISPLAY");
    auto parts = display.split(':');
    // DISPLAY empty or malformed (e.g. unset, as happens when QVD_Client
    // runs headless over SSH with no X session -- qvd-client-qt#112/#116)
    // means parts has a single element and parts[1] is out of range.
    // Fall back to display 0 instead of undefined behaviour; there's no
    // real X session to parse a number out of anyway in that case.
    QString disp = parts.size() > 1 ? QString::fromUtf8(parts[1].split('.')[0]) : QString();
    if (disp.isEmpty()) {
        qWarning() << "DISPLAY" << display << "is empty or malformed, defaulting X display number to 0";
        disp = "0";
    }

    QObject::connect(&m_process, SIGNAL(started()), this, SLOT(processStarted()));
    QObject::connect(&m_process, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(processFinished(int, QProcess::ExitStatus)));
    QObject::connect(&m_process, SIGNAL(readyReadStandardError()), this, SLOT(processStderrReady()));
    QObject::connect(&m_process, SIGNAL(readyReadStandardOutput()), this, SLOT(processStdoutReady()));
    QObject::connect(&m_process, SIGNAL(errorOccurred(QProcess::ProcessError)), this, SLOT(processError(QProcess::ProcessError)));


    m_display = disp.toUShort();

    qDebug() << "DISPLAY is " << display << "; parsed into " << m_display;
#endif
#ifdef Q_OS_MACOS
    QObject::connect(&m_process, SIGNAL(started()), this, SLOT(processStarted()));
    QObject::connect(&m_process, SIGNAL(finished(int,QProcess::ExitStatus)), this, SLOT(processFinished(int,QProcess::ExitStatus)));
    QObject::connect(&m_process, SIGNAL(readyReadStandardError()), this, SLOT(processStderrReady()));
    QObject::connect(&m_process, SIGNAL(readyReadStandardOutput()), this, SLOT(processStdoutReady()));
    QObject::connect(&m_process, SIGNAL(errorOccurred(QProcess::ProcessError)), this, SLOT(processError(QProcess::ProcessError)));
    QObject::connect(&m_ready_timer, SIGNAL(timeout()), this, SLOT(checkServerIsUp()));
    // quartz-wm: se anuncia running() cuando ha arrancado (o ha fallado: la sesion funciona sin marcos).
    QObject::connect(&m_wm, &QProcess::started, this, [this]() {
        qInfo() << "quartz-wm started";
        QTimer::singleShot(300, this, [this]() { if (m_up) emit running(); });
    });
    QObject::connect(&m_wm, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && m_up) {
            qWarning() << "quartz-wm failed to start";
            emit running();
        }
    });
    QObject::connect(&m_wm, &QProcess::readyReadStandardError, this, [this]() { qInfo() << "quartz-wm:" << m_wm.readAllStandardError().trimmed(); });
    QObject::connect(&m_wm, &QProcess::readyReadStandardOutput, this, [this]() { m_wm.readAllStandardOutput(); });
#endif
#ifdef Q_OS_WIN32
    m_xserver_path = PathTools::findBin("vcxsrv", QStringList{"vcxsrv.qvd", "vcxsrv"});

    QObject::connect(&m_process, SIGNAL(started()), this, SLOT(processStarted()));
    QObject::connect(&m_process, SIGNAL(finished(int,QProcess::ExitStatus)), this, SLOT(processFinished(int,QProcess::ExitStatus)));
    QObject::connect(&m_process, SIGNAL(readyReadStandardError()), this, SLOT(processStderrReady()));
    QObject::connect(&m_process, SIGNAL(readyReadStandardOutput()), this, SLOT(processStdoutReady()));

    QObject::connect(&m_process, SIGNAL(errorOccurred(QProcess::ProcessError)), this, SLOT(processError(QProcess::ProcessError)));

    QObject::connect(&m_ready_timer, SIGNAL(timeout()), this, SLOT(checkServerIsUp()));

    QObject::connect(&m_test_socket, SIGNAL(connected()), this, SLOT(serverIsUp()));
    QObject::connect(&m_test_socket, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(socketError(QAbstractSocket::SocketError)));
#endif

}


void XServerLauncher::start() {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    QString user = qgetenv("USER");
    qDebug() << "Allowing user " << user << " to connect to X server";

    m_process.start("xhost", { QString("+SI:localuser:%1").arg(user)});
    qDebug() << "Started process " << m_process.program() << " with args " << m_process.arguments();
#endif
#ifdef Q_OS_WIN32
    if ( m_xserver_path.isEmpty() ) {
        qCritical() << "Can't start X server, no path was set!";
        emit failed("Failed to start X server, binary wasn't found");
        return;
    }

    m_stopping = false;
    m_up = false;
    m_attempts = 0;
    m_display = 9;
    launch();
#endif
#ifdef Q_OS_MACOS
    m_stopping = false;
    m_up = false;
    m_attempts = 0;
    m_app_dir = QCoreApplication::applicationDirPath();
    const QString xbin = QDir::cleanPath(m_app_dir + "/" + XSERVER_REL);
    if (QFileInfo(xbin).isExecutable()) {
        // Servidor X propio dentro de la app: un X por sesion, solo socket unix, se para con la sesion.
        m_own_server = true;
        killStaleServer();
        m_display = 19;
        launch();
        return;
    }
    // Sin servidor propio (bundle sin XSERVER_DIR): se usa un X ya en marcha. No se arranca XQuartz
    // (su arranque normal abre xterm y escucha en TCP segun las preferencias del usuario).
    m_own_server = false;
    QByteArray disp = qgetenv("DISPLAY");
    if (disp.isEmpty() && QFileInfo::exists("/tmp/.X11-unix/X0")) {
        disp = ":0";
    }
    if (disp.isEmpty()) {
        qCritical() << "No bundled X server and no running X server found";
        emit failed("No X server available: this build has no bundled X server and XQuartz is not running");
        return;
    }
    m_display_name = QString::fromUtf8(disp);
    qInfo() << "Using the X server already running at DISPLAY" << m_display_name;
    emit running();
#endif
}

#ifdef Q_OS_MACOS
static bool pidAlive(qint64 pid)
{
    return pid > 1 && (kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM);
}

// Borra el socket /tmp/.X11-unix/X<n> y /tmp/.X<n>-lock de un servidor X nuestro que ya no existe. El
// lock lleva el pid del servidor: solo se toca si es el pid dado o ya no hay ningun proceso con ese pid
// (nunca el display de un servidor vivo, p. ej. el XQuartz del usuario).
static void removeDisplayFiles(int display, qint64 serverPid)
{
    const QString lock = QString("/tmp/.X%1-lock").arg(display);
    const QString sock = QString("/tmp/.X11-unix/X%1").arg(display);
    QFile f(lock);
    qint64 lockPid = 0;
    if (f.open(QIODevice::ReadOnly)) {
        lockPid = f.readAll().trimmed().toLongLong();
        f.close();
    } else if (QFileInfo::exists(lock)) {
        return;                                   // no legible: no es nuestro
    }
    if (lockPid == 0) {                           // sin lock: solo se borra un socket que nadie atiende
        QLocalSocket probe;
        probe.connectToServer(sock);
        if (probe.waitForConnected(200)) { probe.abort(); return; }
    }
    if (lockPid != 0 && lockPid != serverPid && pidAlive(lockPid)) return;
    if (serverPid > 0 && pidAlive(serverPid)) return;
    if (QFile::remove(sock) || QFile::remove(lock)) {
        QFile::remove(lock);
        qInfo() << "Removed leftover X files of display" << display;
    }
}

// Un cierre brusco del cliente (kill -9, fallo) deja huerfano al servidor X: lo recogemos al arrancar
// la siguiente vez. Cada servidor propio anota "pid_servidor pid_cliente" en un fichero del directorio
// temporal del usuario; solo se mata si su cliente ya no existe y el proceso es realmente nuestro.
void XServerLauncher::killStaleServer()
{
    QDirIterator it(QDir::tempPath(), {"qvd-xserver-*.pid"}, QDir::Files);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QList<QByteArray> parts = f.readAll().trimmed().split(' ');
        f.close();
        if (parts.size() == 2) {
            const qint64 server = parts[0].toLongLong(), owner = parts[1].toLongLong();
            if (!pidAlive(owner) && pidAlive(server)) {
                QProcess ps;
                ps.start("/bin/ps", {"-p", QString::number(server), "-o", "command="});
                ps.waitForFinished(2000);
                if (ps.readAllStandardOutput().contains("QVD X Server.app/Contents/MacOS/X11.bin")) {
                    qWarning() << "Stopping X server left over by a previous client, pid" << server;
                    kill(static_cast<pid_t>(server), SIGTERM);
                }
            }
        }
        if (parts.size() != 2 || !pidAlive(parts[1].toLongLong())) {
            // el nombre es qvd-xserver-<pid cliente>-<display>.pid
            const QStringList nameParts = QFileInfo(path).completeBaseName().split('-');
            if (parts.size() == 2 && nameParts.size() == 4) {
                const qint64 server = parts[0].toLongLong();
                if (!pidAlive(server)) removeDisplayFiles(nameParts[3].toInt(), server);
            }
            QFile::remove(path);
        }
    }
}

// Cookie MIT-MAGIC-COOKIE-1 propia en un fichero privado: sin "-ac", solo quien lo lea (este usuario)
// puede hablar con el servidor, aunque el socket de /tmp/.X11-unix sea accesible.
bool XServerLauncher::prepareAuth()
{
    QFile rnd("/dev/urandom");
    if (!rnd.open(QIODevice::ReadOnly)) return false;
    const QByteArray cookie = rnd.read(16);
    rnd.close();
    if (cookie.size() != 16) return false;
    char host[256] = {0};
    gethostname(host, sizeof(host) - 1);

    m_xauth_file = QDir::tempPath() + QString("/qvd-xauth-%1-%2").arg(QCoreApplication::applicationPid()).arg(m_display);
    QFile::remove(m_xauth_file);
    QFile f(m_xauth_file);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QByteArray out;
    auto put16 = [&out](quint16 v) { out.append(char(v >> 8)).append(char(v & 0xff)); };
    auto putStr = [&](const QByteArray &b) { put16(static_cast<quint16>(b.size())); out.append(b); };
    put16(256);                                  // FamilyLocal
    putStr(QByteArray(host));
    putStr(QByteArray::number(m_display));
    putStr("MIT-MAGIC-COOKIE-1");
    putStr(cookie);
    const bool ok = f.write(out) == out.size();
    f.close();
    return ok;
}

void XServerLauncher::cleanupOwnFiles()
{
    if (!m_xauth_file.isEmpty()) {
        QFile::remove(m_xauth_file);
        m_xauth_file.clear();
    }
    QFile::remove(QDir::tempPath() + QString("/qvd-xserver-%1-%2.pid").arg(QCoreApplication::applicationPid()).arg(m_display));
    if (m_server_pid > 0 && !pidAlive(m_server_pid)) {
        removeDisplayFiles(m_display, m_server_pid);
        m_server_pid = 0;
    }
}

void XServerLauncher::startWindowManager()
{
    const QString wm = helperDir() + "/quartz-wm";
    if (!QFileInfo(wm).isExecutable()) {
        qWarning() << "quartz-wm not found at" << wm << "- session windows will have no frame";
        emit running();
        return;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("DISPLAY", m_display_name);
    env.insert("XAUTHORITY", m_xauth_file);
    env.insert("X11_PREFS_DOMAIN", "com.qindel.qvd.X11");   // sus preferencias no son las de XQuartz.org
    // Se puede minimizar: qvd-xraise desminimiza al pulsar el icono de QVD (probado, 12-nov).
    env.insert("QVD_WM_ALLOW_MINIMIZE", "1");
    m_wm.setProcessEnvironment(env);
    m_wm.start(wm, QStringList());
}

void XServerLauncher::raiseActiveSession()
{
    XServerLauncher *l = s_active_launcher;
    if (!l || !l->m_up || l->m_raiser.state() != QProcess::NotRunning) return;
    const QString tool = l->helperDir() + "/qvd-xraise";
    if (!QFileInfo(tool).isExecutable()) return;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("DISPLAY", l->m_display_name);
    env.insert("XAUTHORITY", l->m_xauth_file);
    l->m_raiser.setProcessEnvironment(env);
    qInfo() << "Bringing the session windows to the front";
    l->m_raiser.start(tool, QStringList());
}
#endif

#ifdef Q_OS_MACOS
// Primer display libre de 20 a 63 (el 0 es el de XQuartz.org si el usuario lo tiene abierto) y arranque
// directo de X11.bin del bundle: ni startx, ni xinit, ni xterm, ni launchd, ni preferencias de XQuartz.
void XServerLauncher::launch()
{
    const quint16 first = m_display + 1;
    quint16 chosen = 0;
    for (quint16 d = first < 20 ? 20 : first; d <= 63; d++) {
        if (QFileInfo::exists(QString("/tmp/.X11-unix/X%1").arg(d)) || QFileInfo::exists(QString("/tmp/.X%1-lock").arg(d))) {
            removeDisplayFiles(d, 0);       // solo si el servidor que lo dejo ya no existe
            if (QFileInfo::exists(QString("/tmp/.X11-unix/X%1").arg(d)) || QFileInfo::exists(QString("/tmp/.X%1-lock").arg(d)))
                continue;
        }
        chosen = d;
        break;
    }
    if (chosen == 0) {
        emit failed("No free X display found (:20 to :63 are in use)");
        return;
    }
    m_display = chosen;
    m_display_name = QString(":%1").arg(m_display);
    cleanupOwnFiles();
    m_server_pid = 0;
    if (!prepareAuth()) {
        emit failed("Could not create the X authorization file");
        return;
    }

    const QString xbin = QDir::cleanPath(m_app_dir + "/" + XSERVER_REL);
    const QString res = QDir::cleanPath(m_app_dir + "/../Resources");
    QDir().mkpath(PathTools::getLogDir());
    const QStringList opts{
        m_display_name,
        "-nolisten", "tcp",              // solo socket unix; nunca "-listen tcp" ni "-ac"
        "-noreset",                      // sin reinicio al quedarse sin clientes: perdería la autorización localuser
        "-auth", m_xauth_file,
        "-xkbdir", res + "/xkb",
        "-fp", res + "/fonts/misc",
        // Xquartz no admite -logfile (solo Xorg): su salida ya va al log del cliente
    };
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("DISPLAY");
    env.insert("QVD_XQUARTZ_DIRECT", "1");
    env.insert("QVD_XKB_BINDIR", m_app_dir);       // xkbcomp esta junto al ejecutable
    m_process.setProcessEnvironment(env);
    m_polls = 0;
    qInfo() << "Launching" << xbin << "with arguments" << opts;
    m_process.start(xbin, opts);
}
#endif

#ifdef Q_OS_WIN32
// Picks the first display (10..63) whose port nobody is listening on and starts
// VcXsrv on it. A previous VcXsrv (e.g. orphaned by a crash) or any other program
// may already hold the port; connecting to that one would be mistaken for ours.
void XServerLauncher::launch()
{
    const quint16 first = m_display + 1;
    for (quint16 d = first; d <= 63; d++) {
        QTcpSocket probe;
        probe.setProxy(QNetworkProxy::NoProxy);
        probe.connectToHost("127.0.0.1", 6000 + d);
        bool busy = probe.waitForConnected(300);
        probe.abort();
        if (!busy) {
            QTcpServer listener;
            busy = !listener.listen(QHostAddress::LocalHost, 6000 + d);
        }
        if (busy) {
            qInfo() << "Port" << 6000 + d << "is already in use, skipping display" << d;
            continue;
        }
        m_display = d;
        break;
    }
    if (m_display < first || m_display > 63) {
        emit failed("No free X display found (6010-6063 are in use)");
        return;
    }

    QString log_dir = PathTools::getLogDir();
    QDir().mkpath(log_dir);  // en el portable Data\logs puede no existir y VcXsrv no arranca sin su log
    QString log_name = m_display == 10 ? QString("vcxsrv.log") : QString("vcxsrv-%1.log").arg(m_display);

    auto opts = QStringList({   QString(":%1").arg(m_display),
                                "-listen", "local",
                                "-nolisten", "inet6",
                                "-multiwindow",
                                "-notrayicon",
                                "-nowinkill",
                                "-clipboard",
                                "+bs",
                               // "-wm",
                                //"-listen", "tcp",
                                "-silent-dup-error",
                                // Sin "-ac": control de acceso por host activo, VcXsrv solo
                                // acepta clientes de este equipo (nxproxy conecta por 127.0.0.1).
                                "-nomultimonitors",
                                "-logfile", QDir::toNativeSeparators(log_dir + "/" + log_name),
                            });

    QFileInfo fi(m_xserver_path);

    m_polls = 0;
    qInfo() << "Launching " << m_xserver_path << " with arguments " << opts << " in " << fi.path();
    m_process.setWorkingDirectory(fi.path());
    m_process.start(m_xserver_path, opts);
}
#endif

void XServerLauncher::stop() {
#ifdef Q_OS_MACOS
    if (m_own_server) {
        // El servidor X se lanzo para esta sesion: termina con ella (normal, desconexion o error).
        m_stopping = true;
        m_up = false;
        if (s_active_launcher == this) s_active_launcher = nullptr;
        m_ready_timer.stop();
        if (m_raiser.state() != QProcess::NotRunning) m_raiser.kill();
        if (m_wm.state() != QProcess::NotRunning) {
            m_wm.terminate();
            if (!m_wm.waitForFinished(1500)) { m_wm.kill(); m_wm.waitForFinished(1000); }
        }
        if (m_process.state() != QProcess::NotRunning) {
            qInfo() << "Stopping X server";
            m_process.terminate();
            if (!m_process.waitForFinished(3000)) {
                qWarning() << "X server did not exit on SIGTERM, killing it";
                m_process.kill();
                m_process.waitForFinished(2000);
            }
        }
        cleanupOwnFiles();
    }
#endif
#ifdef Q_OS_WIN32
    // Terminate the VcXsrv we started; its exit is not a failure.
    m_stopping = true;
    m_up = false;
    m_ready_timer.stop();
    m_test_socket.abort();
    if (m_process.state() != QProcess::NotRunning) {
        qInfo() << "Stopping X server";
        m_process.kill();
        m_process.waitForFinished(3000);
    }
#endif
    emit stopped();
}

void XServerLauncher::processStarted()
{
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    qDebug() << "xhost process started";
#endif
#ifdef Q_OS_WIN32
    qDebug() << "X server started, waiting for it to accept connections...";
    m_ready_timer.setSingleShot(false);
    m_ready_timer.start(100);
#endif
#ifdef Q_OS_MACOS
    qDebug() << "X server started, waiting for it to accept connections...";
    m_server_pid = m_process.processId();
    QFile pidf(QDir::tempPath() + QString("/qvd-xserver-%1-%2.pid").arg(QCoreApplication::applicationPid()).arg(m_display));
    if (pidf.open(QIODevice::WriteOnly)) {
        pidf.write(QByteArray::number(m_process.processId()) + " " + QByteArray::number(QCoreApplication::applicationPid()));
    }
    m_ready_timer.setSingleShot(false);
    m_ready_timer.start(100);
#endif
}

void XServerLauncher::processFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    qDebug() << "xhost process finished with exit code" << exitCode << ", status" << exitStatus;
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    // On Linux/FreeBSD m_process is xhost, a fire-and-forget helper: it
    // finishing means it's safe to proceed.
    emit running();
#endif
#ifdef Q_OS_MACOS
    // m_process es el servidor X propio: debe vivir toda la sesion.
    if (m_stopping) {
        return;
    }
    m_ready_timer.stop();
    if (!m_up && ++m_attempts < 5 && m_display < 63) {
        qWarning() << "X server exited on display" << m_display << "before accepting connections (exit code" << exitCode << "), trying another display";
        if (m_server_pid > 0) { removeDisplayFiles(m_display, m_server_pid); m_server_pid = 0; }
        launch();
        return;
    }
    if (m_up && exitCode == 0 && exitStatus == QProcess::NormalExit) {
        // Cmd+Q con la ventana de la sesion delante cierra el servidor X: es el usuario cerrando la sesion.
        qInfo() << "X server closed by the user, ending the session";
        m_up = false;
        if (m_server_pid > 0) { removeDisplayFiles(m_display, m_server_pid); m_server_pid = 0; }
        emit closedByUser();
        return;
    }
    qWarning() << "X server exited unexpectedly (exit code" << exitCode << ", status" << exitStatus << ")";
    m_up = false;
    emit failed(QString("The X server exited unexpectedly (exit code %1)").arg(exitCode));
#endif
#ifdef Q_OS_WIN32
    // On Windows m_process is the X server itself (VcXsrv), expected to
    // keep running for the whole session -- it finishing here means it
    // crashed or failed to start (e.g. a leftover instance from a
    // previous session already holding the port). The real "ready"
    // signal on Windows is serverIsUp(), reached by polling the port
    // (see checkServerIsUp()/m_ready_timer). Emitting running() here too
    // used to fire it twice for a single connection attempt, starting a
    // second NX session on top of a dead X server and breaking both.
    if (m_stopping) {
        return;
    }
    m_ready_timer.stop();
    if (!m_up && ++m_attempts < 5 && m_display < 63) {
        qWarning() << "VcXsrv exited on display" << m_display << "before accepting connections (exit code" << exitCode << "), trying another display";
        launch();
        return;
    }
    qWarning() << "VcXsrv exited unexpectedly (exit code" << exitCode << ", status" << exitStatus << ")";
    emit failed(QString("VcXsrv exited unexpectedly (exit code %1)").arg(exitCode));
#endif
}

void XServerLauncher::processError(QProcess::ProcessError error)
{
    qDebug() << "xhost process failed with error" << error;
#ifdef Q_OS_WIN32
    // Only a failure to launch VcXsrv is reported here; a crash is handled by processFinished().
    if (error == QProcess::FailedToStart && !m_stopping) {
        m_ready_timer.stop();
        emit failed(QString("Failed to start X server %1").arg(m_xserver_path));
    }
#elif defined(Q_OS_MACOS)
    // Only a failure to launch is reported here; a crash is handled by processFinished().
    if (error == QProcess::FailedToStart && !m_stopping) {
        m_ready_timer.stop();
        emit failed(QString("Failed to start the bundled X server (%1)").arg(m_process.program()));
    }
#else
    emit running();
#endif
}

void XServerLauncher::processStdoutReady()
{
    QByteArray data = m_process.readAllStandardOutput();
#ifdef Q_OS_MACOS
    qInfo() << "X server out: " << data.trimmed();
#else
    qInfo() << "xhost out: " << data;
#endif
}

void XServerLauncher::processStderrReady()
{
    QByteArray data = m_process.readAllStandardError();
#ifdef Q_OS_MACOS
    qInfo() << "X server err: " << data.trimmed();
#else
    qInfo() << "xhost err: " << data;
#endif
}


void XServerLauncher::socketError([[maybe_unused]] QAbstractSocket::SocketError error)
{

}

#ifdef Q_OS_MACOS
void XServerLauncher::checkServerIsUp()
{
    if (++m_polls > 300) {
        m_ready_timer.stop();
        emit failed("The X server did not accept connections after 30 seconds");
        return;
    }
    const QString sock = QString("/tmp/.X11-unix/X%1").arg(m_display);
    if (!QFileInfo::exists(sock)) return;
    QLocalSocket probe;
    probe.connectToServer(sock);
    if (probe.waitForConnected(200)) {
        probe.abort();
        serverIsUp();
    }
}

void XServerLauncher::serverIsUp()
{
    // Solo cuenta el servidor que acabamos de lanzar.
    if (m_process.state() != QProcess::Running || m_up) {
        return;
    }
    qInfo() << "X server is up on" << m_display_name;
    m_up = true;
    m_ready_timer.stop();
    s_active_launcher = this;
    // nxagent no presenta cookie (el servidor QVD lo lanza sin ella): se autoriza solo a este usuario
    // local por el socket unix (sin TCP). Ni la red ni otros usuarios del Mac pueden conectar.
    {
        const QString tool = helperDir() + "/qvd-xlocaluser";
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("DISPLAY", m_display_name);
        env.insert("XAUTHORITY", m_xauth_file);
        p.setProcessEnvironment(env);
        p.start(tool, QStringList());
        if (!p.waitForFinished(5000) || p.exitCode() != 0)
            qWarning() << "qvd-xlocaluser failed:" << p.readAllStandardError() << "exit" << p.exitCode();
        else
            qInfo() << p.readAllStandardOutput().trimmed();
    }
    startWindowManager();   // emite running() cuando quartz-wm ha arrancado
}
#endif

#ifdef Q_OS_WIN32
void XServerLauncher::checkServerIsUp()
{
    if (++m_polls > 300) {
        m_ready_timer.stop();
        emit failed("VcXsrv did not accept connections after 30 seconds");
        return;
    }
    qDebug() << QString("Trying to connect to the X server on port %1").arg(6000+m_display);
    m_test_socket.setProxy(QNetworkProxy::NoProxy);
    m_test_socket.connectToHost("127.0.0.1", 6000 + m_display);
}

void XServerLauncher::serverIsUp()
{
    // Only the VcXsrv we just launched counts, not whatever else listens on the port.
    if (m_process.state() != QProcess::Running) {
        m_test_socket.close();
        return;
    }
    qInfo() << "X server is up!";
    m_up = true;
    m_ready_timer.stop();
    m_test_socket.close();
    emit running();
}
#endif


XServerLauncher::~XServerLauncher()
{
#ifdef Q_OS_MACOS
    if (m_own_server) stop();
#endif

}
