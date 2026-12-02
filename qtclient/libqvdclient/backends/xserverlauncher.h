#ifndef XSERVERLAUNCHER_H
#define XSERVERLAUNCHER_H

#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QTcpSocket>
#include "qvdclient_global.h"

/**
 * @brief Launcher for X servers
 *
 * This class ensures an X server is up and running for NX (or anything else that might need it)
 * to connect to. It's OS specific.
 *
 * On \b{Windows}, it starts Vcxsrv and waits for it to come up and start accepting connections.
 *
 * On \b{Linux}, it doesn't do anything.
 *
 * On \b{macOS}, it starts the X server bundled inside the app (Contents/Helpers/QVD X Server.app,
 * xorg-server XQuartz branch) on a free display, Unix socket only (-nolisten tcp), with a private
 * MIT-MAGIC-COOKIE file and quartz-wm as window manager, and stops both with the session. Nothing
 * of the user's XQuartz (preferences, launchd agent, xinitrc) is used or changed. Without the
 * bundled server it falls back to an X server already running (DISPLAY or /tmp/.X11-unix/X0).
 *
 *
 */
class LIBQVDCLIENT_EXPORT XServerLauncher : public QObject
{
    Q_OBJECT

public:
    XServerLauncher();
    ~XServerLauncher();

    /**
     * @brief Start the X server
     *
     * Emits the running() signal once it's up, or failed() if something has gone wrong.
     */
    void start();

    /**
     * @brief Stops the X server
     *
     * Emits the stopped() signal once it's down.
     */
    void stop();

    /**
     * @brief X11 display
     * @return The display number the X server is using
     */
    quint16 display() const { return m_display; }

#ifdef Q_OS_MACOS
    /// True when this launcher started (and owns) the X server of the session.
    bool ownsServer() const { return m_own_server; }
    /// DISPLAY value for X clients (":20" for the own server, the inherited one otherwise).
    QString displayName() const { return m_display_name; }
    /// XAUTHORITY file with the cookie of the own server (empty when not owned).
    QString xauthorityFile() const { return m_xauth_file; }
    /// Brings the session windows of the running own server to the front and restores minimized
    /// ones. Does nothing when no own server is running. Safe to call at any time.
    static void raiseActiveSession();
#endif

private:
    QString m_xserver_path;
    QTimer m_ready_timer;
    QTcpSocket m_test_socket;
    quint16 m_display = 0;
    bool m_stopping = false;
    bool m_up = false;
    int m_attempts = 0;
    int m_polls = 0;
#ifdef Q_OS_MACOS
    bool m_own_server = false;
    QString m_display_name;
    QString m_xauth_file;
    QString m_app_dir;
    qint64 m_server_pid = 0;
    /// Ayudantes que hablan con el servidor X (quartz-wm, qvd-xraise, qvd-xlocaluser): viven dentro del
    /// bundle auxiliar "QVD X Server.app" (LSUIElement) para que macOS no les ponga icono propio en el Dock.
    QString helperDir() const { return m_app_dir + "/../Helpers/QVD X Server.app/Contents/MacOS"; }
    QProcess m_wm;       // quartz-wm
    QProcess m_raiser;   // qvd-xraise
    void startWindowManager();
    bool prepareAuth();
    void cleanupOwnFiles();
    static void killStaleServer();
#endif

    // QProcess may emit events during destruction, such as handling the last messages emitted by the process.
    // The last declared member will be the first to be destroyed, so QProcess has to be last here, ensuring
    // the rest of the class is still there to deal with any last-time events.
    QProcess m_process;

private slots:
    void processStarted();
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void processError(QProcess::ProcessError error);
    void processStdoutReady();
    void processStderrReady();
#if defined(Q_OS_WIN32) || defined(Q_OS_MACOS)
    void launch();
    void checkServerIsUp();
    void serverIsUp();
#endif
    void socketError(QAbstractSocket::SocketError error);

signals:
    void running();
    void stopped();
    void failed(const QString &error);
    /// macOS: the user closed the session's X server (Cmd+Q on the session window): normal end, not an error.
    void closedByUser();
};



#endif // XSERVERLAUNCHER_H


