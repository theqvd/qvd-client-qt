#include "pulseaudio.h"
#include <QFile>
#include <QDir>

#include <QDebug>
#include <QRegularExpression>
#include <QVersionNumber>
#include <helpers/pathtools.h>

#ifdef Q_OS_UNIX
#include <signal.h>
#endif


PulseAudio::PulseAudio()
{

    m_qvd_pulseaudio_path = PathTools::findBin("pulseaudio");
    m_qvd_pulseaudio_home = PathTools::getPulseaudioHome();
    m_qvd_pulseaudio_config = PathTools::getPulseaudioBaseConfig();


    QObject::connect(&m_process, &QProcess::started, this, &PulseAudio::processStarted);
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
    QObject::connect(&m_process, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished), this, &PulseAudio::processFinished);
#else
    QObject::connect(&m_process, static_cast<void(QProcess::*)(int,QProcess::ExitStatus)>(&QProcess::finished), this, &PulseAudio::processFinished);
#endif
    QObject::connect(&m_process, &QProcess::errorOccurred, this, &PulseAudio::processError);
    QObject::connect(&m_process, &QProcess::readyReadStandardOutput, this, &PulseAudio::processReadyReadOutput);
    QObject::connect(&m_process, &QProcess::readyReadStandardError, this, &PulseAudio::processReadyReadError);


    QObject::connect(&m_connection_timer, &QTimer::timeout, this, &PulseAudio::connectionTimerTick);
    QObject::connect(&m_pulse_socket, &QLocalSocket::connected, this, &PulseAudio::socketConnected);
    QObject::connect(&m_pulse_socket, &QLocalSocket::disconnected, this, &PulseAudio::socketDisconnected);

    // Qt 5.15
    //QObject::connect(&m_pulse_socket, &QLocalSocket::errorOccurred, this, &PulseAudioBase::socketError);

}

PulseAudio::~PulseAudio()
{

}

void PulseAudio::connectExisting(const QString &pulseaudio_dir)
{
    Q_UNUSED(pulseaudio_dir);

    qDebug("Starting connection to existing PulseAudio");
    m_using_existing_process = true;

    // Talk to the system's audio server via `pactl` rather than the classic
    // module-cli-protocol socket ($XDG_RUNTIME_DIR/pulse/cli). PipeWire's
    // pulse-compat layer (pipewire-pulse, the default on Ubuntu 22.04+ and
    // most modern distros) never loads module-cli-protocol or creates that
    // socket, so the old connection to an *existing, foreign* server never
    // completed against it (qvd-client-qt#61). pactl always speaks the
    // native protocol, which both real PulseAudio and pipewire-pulse
    // implement, so it works against either without needing to detect
    // which one is running.
    m_pactl_path = PathTools::findBin("pactl");
    if (m_pactl_path.isEmpty()) {
        qCritical() << "pactl not found, cannot reach the system's PulseAudio/PipeWire";
        emit error("pactl not found");
        return;
    }

    // Async, like the rest of this class' API: callers (e.g. ConnectAudio)
    // connect to started()/error() before invoking connectExisting() and
    // expect the result later via the event loop, not a blocking call.
    QObject::connect(&m_pactl_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                      this, &PulseAudio::pactlInfoFinished);
    m_pactl_process.start(m_pactl_path, {"info"});
}

void PulseAudio::pactlInfoFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
        qCritical() << "System audio server not reachable via pactl (exit code" << exitCode << ")";
        emit error("Failed to reach the system's PulseAudio/PipeWire via pactl");
        return;
    }

    QString info = QString::fromUtf8(m_pactl_process.readAllStandardOutput());
    qInfo() << "pactl info: " << info;

    // e.g. "Server Version: 15.0.0" (pipewire-pulse) or "16.1.0" (real PulseAudio).
    QRegularExpression version(QStringLiteral("Server Version:\\s*([.0-9]+)"));
    QRegularExpressionMatch match = version.match(info);
    if (match.hasMatch()) {
        m_version = QVersionNumber::fromString(match.captured(1));
    }

    qInfo() << "Reached system audio server via pactl, version " << m_version.toString();
    m_existing_connected = true;

    emit started();
}

void PulseAudio::start()
{

    qInfo() << "Starting pulseaudio";
    QDir dir;
    dir.mkpath(m_qvd_pulseaudio_home);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    qInfo() << "PULSE_RUNTIME_PATH is " << m_qvd_pulseaudio_home;

    env.insert("PULSE_RUNTIME_PATH", m_qvd_pulseaudio_home);

    if (!m_qvd_pulseaudio_state_path.isEmpty()) {
        qInfo() << "PULSE_STATE_PATH is " << m_qvd_pulseaudio_state_path;
        env.insert("PULSE_STATE_PATH", m_qvd_pulseaudio_state_path);
    }

#ifdef Q_OS_MACOS
    // La cookie de autenticacion de PulseAudio se guarda en $XDG_CONFIG_HOME/pulse: se lleva a nuestro
    // directorio para no crear nada en ~/.config del usuario.
    env.insert("XDG_CONFIG_HOME", m_qvd_pulseaudio_home + "/config");
#endif
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    m_daemon_ready = false;
#endif
    m_process.setProcessEnvironment(env);

    QStringList args = QStringList({
                                       "-n",                           /* don't load the default config */
                                       "-v",                           /* verbose output */
                                       "-F",  m_qvd_pulseaudio_config, /* use our config file */
                                       "--exit-idle-time=-1",          /* never exit automatically */
                                   });
#ifdef Q_OS_MACOS
    // Portable (#138): modulos dentro de la app (Contents/PlugIns/pulseaudio-modules), no en la ruta
    // compilada de Homebrew. Sin daemon.conf ni cliente.conf del sistema: valores por defecto.
    const QString module_dir = PathTools::getPulseaudioModuleDir();
    if (!module_dir.isEmpty()) {
        args << QString("--dl-search-path=%1").arg(module_dir);
    }
    args << "--disable-shm" << "--use-pid-file=no";
#endif
#ifdef Q_OS_WIN
    // Al terminar el demonio con kill() queda el fichero de PID; si Windows ha dado ese PID a otro proceso,
    // el siguiente arranque sale con "Daemon already running" y la sesion se queda sin audio (visto en la
    // segunda sesion seguida). El demonio es privado de cada sesion: no hace falta fichero de PID.
    args << "--use-pid-file=no";
#endif
                                      // QString("--log-target=file:%1/pa.log").arg(m_qvd_pulseaudio_home)});

    qInfo() << "Starting pulseaudio at " << m_qvd_pulseaudio_path << " with args " << args;
    m_process.start(m_qvd_pulseaudio_path, args);



}

void PulseAudio::activateSocket()
{

    if ( ! m_using_existing_process && (m_process.state() != QProcess::Running) ) {
        qWarning() << "Not activating socket, process is in state " << m_process.state();
        return;
    }

#ifdef Q_OS_UNIX
    int pid;

    if ( m_using_existing_process ) {
        pid = m_pid;
    } else {
        pid = static_cast<pid_t>(m_process.processId());
    }

    qDebug() << "Sending SIGUSR2 to PID " << pid;
    kill( pid, SIGUSR2);
#endif
}

QString PulseAudio::sendCommand(const QString &command)
{
    if ( m_using_existing_process ) {
        // pactl expects each word as its own argv token, same as it would
        // be typed on a command line (e.g. "load-module
        // module-native-protocol-tcp auth-anonymous=1 listen=127.0.0.1
        // port=1234").
        QStringList args = command.split(' ', Qt::SkipEmptyParts);

        qInfo() << "Sending pactl command: " << args;

        QProcess proc;
        proc.start(m_pactl_path, args);
        if ( !proc.waitForFinished(3000) ) {
            qCritical() << "pactl command timed out: " << command;
            return "";
        }

        QString out = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
        if ( proc.exitCode() != 0 ) {
            qCritical() << "pactl command failed: " << command << "; stderr: "
                         << QString::fromUtf8(proc.readAllStandardError());
        }
        return out;
    }

    if ( !m_pulse_socket.isValid() ) {
        qCritical() << "Attempted to send command " << command << " while not connected! Socket is in state " << m_pulse_socket.state();
        return "";
    }

    qInfo() << "Sending command: " << command;
    qint64 bytes = 0;

    QString cmd = command + "\n";
    bytes = m_pulse_socket.write(cmd.toUtf8());
    m_pulse_socket.flush();
    m_pulse_socket.waitForBytesWritten(100);

    qInfo() << "Wrote " << bytes << "bytes";

    QByteArray buf;
    QString strdata;

    while(m_pulse_socket.state() == QLocalSocket::ConnectedState ) {
        m_pulse_socket.waitForReadyRead(100);
        qInfo() << "Reading data";
        QByteArray data = m_pulse_socket.read(4096);

        qInfo() << "Data read: " << data << "; " << data.length() << " bytes";
        buf += data;
        strdata = QString::fromUtf8(buf);

        if ( strdata.contains(PULSEAUDIO_PROMPT) ) {
            break;
        }
    }

    strdata.chop(PULSEAUDIO_PROMPT.length());

    return strdata;
}

void PulseAudio::stop()
{
#if defined(Q_OS_WIN)
    // En Windows stop() no hacia nada y el PulseAudio propio quedaba vivo tras salir el cliente.
    // terminate() en Windows solo manda WM_CLOSE (documentacion de QProcess), que pulseaudio.exe,
    // sin ventana, no atiende: se termina con kill().
    if (m_process.state() != QProcess::NotRunning) {
        qInfo() << "Stopping pulseaudio";
        m_process.kill();
        m_process.waitForFinished(2000);
    }
#elif defined(Q_OS_MACOS) || defined(Q_OS_LINUX)
    // El demonio propio vive solo mientras dura la sesion de audio (en Linux quedaba huerfano al salir).
    // El PulseAudio del sistema (m_using_existing_process) no se toca.
    if (!m_using_existing_process && m_process.state() != QProcess::NotRunning) {
        qInfo() << "Stopping pulseaudio";
        m_process.terminate();
        if (!m_process.waitForFinished(2000)) {
            m_process.kill();
            m_process.waitForFinished(1000);
        }
    }
#endif

}

bool PulseAudio::isQvdPulseaudioInstalled()
{
    return false;
}

bool PulseAudio::isOpusSupported()
{
    return false;
}

bool PulseAudio::isRunning()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    if ( m_daemon_ready ) {
        return true;
    }
#endif
    if ( m_using_existing_process ) {
        return m_existing_connected;
    }
    return m_pulse_socket.isValid();
}

QString PulseAudio::getPulseModuleExtension()
{
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    return ".so";
#endif
#ifdef Q_OS_DARWIN
    return ".dylib";
#endif
#ifdef Q_OS_WIN
    return ".dll";
#endif
}

QString PulseAudio::getPulseSocketPath()
{
    return QString("%1/cli").arg(m_qvd_pulseaudio_home);
}

QString PulseAudio::getPulseModulePath()
{
    return QString("");
}

void PulseAudio::processStarted()
{
    qInfo() << "Pulse process started, waiting for initialization";
}

void PulseAudio::processReadyReadOutput()
{
    auto data = QString(m_process.readAllStandardOutput());


    qInfo() << "Pulse: " << data;
}

void PulseAudio::processReadyReadError()
{
    auto data = m_process.readAllStandardError();
    m_pulse_err_buf.add(data);



    //auto lines = getLines(m_pulse_out_buffer, data);
    while(m_pulse_err_buf.hasLine()) {
        auto line = m_pulse_err_buf.getLine();

    //for( auto line : lines) {
        // PulseAudio antepone el nivel a cada linea de su log (E:, W:, I:, D:): se respeta; sin nivel, debug
        if (line.startsWith("E:"))
            qCritical() << "PA: " << line;
        else if (line.startsWith("W:"))
            qWarning() << "PA: " << line;
        else if (line.startsWith("I:"))
            qInfo() << "PA: " << line;
        else
            qDebug() << "PA: " << line;

        if ( line.contains("Daemon startup complete") ) {
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
            // El PulseAudio de Homebrew aborta (assert en pulsecore/object.h) en cuanto un cliente conecta
            // al modulo CLI, asi que en macOS no se usa: el audio se configura entero en el .pa de arranque
            // (native-protocol-tcp + coreaudio) y basta saber que el demonio ha arrancado.
            // En Windows es igual: el .pa generado (native-protocol-tcp + waveout) no carga el modulo CLI
            // y SIGUSR2 no existe, asi que sin esto started() no llegaba nunca.
            qInfo() << "PulseAudio daemon running";
            m_daemon_ready = true;
            emit started();
            continue;
#endif
            qInfo() << "PulseAudio daemon running, requesting socket";

            activateSocket();

            //m_connection_timer.setInterval(500);
            //m_connection_timer.start();
        }

        if ( line.contains("Loaded \"module-cli-protocol") || line.contains("Failed to load module \"module-cli-protocol")) {
            // Either we loaded the module, or tried to load it a second time
            qInfo() << "PulseAudio daemon ready for connection";
            qInfo() << "Connecting to socket " << getPulseSocketPath();
            m_pulse_socket.connectToServer(getPulseSocketPath());
        }
    }
}

void PulseAudio::connectionTimerTick()
{
    //activateSocket();
    //if (!QFile::exists(getPulseModulePath())) {
    //    return;
    //}

    qInfo() << "Timer: attempting connection to pulseaudio socket " << getPulseSocketPath();
    m_pulse_socket.connectToServer(getPulseSocketPath());
}

void PulseAudio::socketConnected()
{
    qInfo() << "Socket connected";
    m_connection_timer.stop();

    QString greeting = sendCommand("hello");
    QRegularExpression version = QRegularExpression("PulseAudio ([.0-9A-Za-z_-]+)");
    QRegularExpressionMatch match = version.match(greeting);

    if ( match.hasMatch() ) {
        qInfo() << "Captured: " << match.captured(1);
        m_version = QVersionNumber::fromString( match.captured(1) );
    }

    emit started();
}

void PulseAudio::socketDisconnected()
{
    qWarning() << "Pulse socket disconnected!";
}

void PulseAudio::socketError(QLocalSocket::LocalSocketError err)
{
    qCritical() << "Socket error: " << err;
    emit error(QString("Failed to connect to socket, error %1").arg(err));
}

QStringList PulseAudio::getLines(QString &buffer, const QString &new_data)
{
    QStringList ret;
    int pos = 0;
    int newline_pos = 0;

    buffer += new_data;

    while( (newline_pos =  buffer.indexOf("\n", pos)) != -1 ) {
        QString line = buffer.mid(pos, newline_pos - pos);
        while( line.right(1) == "\n" || line.right(1) == "\r" ) {
            line.chop(1);
        }

        qInfo() << "Line: " << line;
        ret.append( line );

        pos = newline_pos+1;
    }

    buffer = buffer.right(buffer.length() - pos - 1);

    return ret;
}

QString PulseAudio::getQvdPulseaudioConfig() const
{
    return m_qvd_pulseaudio_config;
}

void PulseAudio::setQvdPulseaudioConfig(const QString &qvd_pulseaudio_config)
{
    m_qvd_pulseaudio_config = qvd_pulseaudio_config;
}

QString PulseAudio::getQvdPulseaudioPath() const
{
    return m_qvd_pulseaudio_path;
}

void PulseAudio::setQvdPulseaudioPath(const QString &qvd_pulseaudio_path)
{
    m_qvd_pulseaudio_path = qvd_pulseaudio_path;
}

QString PulseAudio::getPulseaudioHome() const
{
    return m_qvd_pulseaudio_home;
}

void PulseAudio::setPulseaudioHome(const QString &pulseaudio_home)
{
    m_qvd_pulseaudio_home = pulseaudio_home;
}

QString PulseAudio::getPulseaudioStatePath() const
{
    return m_qvd_pulseaudio_state_path;
}

void PulseAudio::setPulseaudioStatePath(const QString &pulseaudio_state_path)
{
    m_qvd_pulseaudio_state_path = pulseaudio_state_path;
}

void PulseAudio::processError(QProcess::ProcessError err)
{
    m_connection_timer.stop();
    emit error(QString("Process error %1").arg(err));
}

void PulseAudio::processFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    m_connection_timer.stop();
    qWarning() << "PulseAudio finished with code " << exitCode << "; status " << exitStatus;
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    // Salio antes de estar listo (p. ej. puerto ocupado): que la sesion no espere al plazo maximo
    if (!m_daemon_ready && exitStatus == QProcess::NormalExit)
        emit error(QString("PulseAudio exited with code %1 before it was ready").arg(exitCode));
#endif
}
