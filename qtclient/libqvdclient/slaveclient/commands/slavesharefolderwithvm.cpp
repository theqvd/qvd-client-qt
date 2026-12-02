#include <QtGlobal>
#include <QFileInfo>
#include <QDir>
#include <QUuid>
#include "slavesharefolderwithvm.h"

#include <sys/types.h>
#include <cstring>
#include <cerrno>

#ifdef Q_OS_UNIX
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <set>
#include <QSocketNotifier>
#include <QCoreApplication>
#endif

#ifdef Q_OS_WIN32
#include <WinSock2.h>
#include <errhandlingapi.h>
#include <windows.h>
#endif

#include "helpers/pathtools.h"

#ifdef Q_OS_UNIX

// Track sftp-server child PIDs. Only ever touched from the Qt event loop
// thread (see below), never from signal handler context.
static std::set<pid_t> g_sftpServerPids;

// Self-pipe used to get out of signal handler context as fast as possible.
// SIGCHLD can interrupt the main thread at any point, including in the
// middle of a malloc/free or of mutating g_sftpServerPids; the previous
// version of this handler called qInfo() (which allocates) and iterated/
// erased from a std::set directly from the handler, which is undefined
// behaviour (none of that is async-signal-safe) and a plausible cause of
// the intermittent, random-address segfaults reported in qvd-client-qt#69.
// write() to a pipe is async-signal-safe; the actual reaping runs later,
// on the main thread, via QSocketNotifier.
static int g_sigchld_pipe[2] = {-1, -1};

static void reapSftpServerChildren()
{
    int status = 0;
    std::set<pid_t> reaped;
    for (auto pid : g_sftpServerPids) {
        pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) {
            qInfo() << "Reaped sftp-server child process" << pid << "status" << status;
            reaped.insert(pid);
        }
    }
    for (auto pid : reaped) {
        g_sftpServerPids.erase(pid);
    }
}

// Previous SIGCHLD disposition. On macOS Qt's QProcess learns that its
// children (nxproxy, the X server...) exited through its own SIGCHLD handler
// (forkfd); replacing it without chaining means QProcess never sees nxproxy
// finish and the client hangs after the session ends.
static struct sigaction g_previous_sigchld;

static void sigchldHandler(int sig, siginfo_t *info, void *context)
{
    // Async-signal-safe only: no qInfo(), no STL, no malloc.
    const int saved_errno = errno;
    char c = 0;
    ssize_t ignored = write(g_sigchld_pipe[1], &c, 1);
    (void)ignored;
    errno = saved_errno;

    if (g_previous_sigchld.sa_flags & SA_SIGINFO) {
        if (g_previous_sigchld.sa_sigaction != nullptr) {
            g_previous_sigchld.sa_sigaction(sig, info, context);
        }
    } else if (g_previous_sigchld.sa_handler != SIG_DFL && g_previous_sigchld.sa_handler != SIG_IGN &&
               g_previous_sigchld.sa_handler != nullptr) {
        g_previous_sigchld.sa_handler(sig);
    }
}

static void installSftpServerSigchldHandler()
{
    static bool installed = false;
    if (installed) {
        return;
    }
    installed = true;

    if (pipe(g_sigchld_pipe) != 0) {
        qCritical() << "Failed to create SIGCHLD self-pipe:" << strerror(errno);
        return;
    }
    fcntl(g_sigchld_pipe[0], F_SETFL, fcntl(g_sigchld_pipe[0], F_GETFL, 0) | O_NONBLOCK);
    fcntl(g_sigchld_pipe[1], F_SETFL, fcntl(g_sigchld_pipe[1], F_GETFL, 0) | O_NONBLOCK);

    // Leaked intentionally: this notifier lives for the process lifetime,
    // same as the pipe and the signal handler installation below.
    auto *notifier = new QSocketNotifier(g_sigchld_pipe[0], QSocketNotifier::Read);
    // Zero-arg lambda: Qt allows a slot to take fewer arguments than the
    // signal provides, which sidesteps the QSocketDescriptor-vs-int
    // activated() overload differences across Qt versions.
    QObject::connect(notifier, &QSocketNotifier::activated, qApp, []() {
        char buf[64];
        while (read(g_sigchld_pipe[0], buf, sizeof(buf)) > 0) {
            // Drain the pipe; a single wakeup is enough to reap everyone.
        }
        reapSftpServerChildren();
    });

    struct sigaction sa;
    sa.sa_sigaction = sigchldHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART | SA_NOCLDSTOP | SA_SIGINFO;
    sigaction(SIGCHLD, &sa, &g_previous_sigchld);
}
#endif

SlaveShareFolderWithVM::~SlaveShareFolderWithVM()
{
    qWarning() << "Destroying SlaveShareFolderWithVM";
}

void SlaveShareFolderWithVM::run()
{
    QUrl url("http://localhost");
    url.setPath("/shares/" + m_folder);

    QNetworkRequest req = createRequest(url);
    req.setRawHeader("Connection", "Upgrade");
    req.setRawHeader("Upgrade", "qvd:sftp/1.0");

#ifdef Q_OS_WIN
    // On Windows the client ships win-sftp-server.exe (salva/win-sftp-server),
    // which supports receiving the TCP socket via WSADuplicateSocketW info
    // file (-F). Plain "sftp-server" is the OpenSSH binary used on UNIX and
    // is never installed on Windows.
    m_sftp_server_binary = PathTools::findBin("win-sftp-server");
#else
    m_sftp_server_binary = PathTools::findBin("sftp-server");
#endif
    qInfo() << "My sftp_server is in " << m_sftp_server_binary;

    QVDNetworkReply *ret = m_http->put(req, nullptr);
    connect(ret, &QVDNetworkReply::finished, this, &SlaveShareFolderWithVM::http_finished);
}

void SlaveShareFolderWithVM::http_finished()
{
#ifdef Q_OS_UNIX
    QVDNetworkReply *reply = qobject_cast<QVDNetworkReply*>(sender());
    if (!reply ) {
        qCritical() << "Not a QNetworkReply!";
        return;
    }

    //if (!checkReply(reply)) {
    //	return;
    //}

    int http_code = reply->attribute(QNetworkRequest::Attribute::HttpStatusCodeAttribute).toInt();
    qInfo() << "Reply from the VM: " << http_code;

    if ( http_code != HTTP_SWITCHING_PROTOCOLS ) {
        qWarning() << "Non-successful result: " << http_code;
        emit commandFailed();
        return;
    }

    QStringList args;
    args.append(m_sftp_server_binary);
    // Install SIGCHLD handler once (safe to call multiple times)
    installSftpServerSigchldHandler();
    args.append("-e");

    qInfo() << "Will run " << m_sftp_server_binary << " with args " << args;


    if (! QFileInfo::exists(m_sftp_server_binary)) {
        setError(SlaveShareFolderWithVM::BinaryNotFound);
        emit commandFailed();
        return;
    }

    auto info = QFileInfo(m_sftp_server_binary);
    if (!info.isExecutable()) {
        setError(SlaveShareFolderWithVM::BinaryNotExecutable);
        emit commandFailed();
        return;
    }

    if ( !QDir::setCurrent(m_folder) ) {
        setError(SlaveShareFolderWithVM::DirectoryNotFound);
        emit commandFailed();
        return;
    }

    char **argv = new char*[ static_cast<unsigned long>(args.count() + 1 )];

    for(int i=0;i<args.count();i++) {
        argv[i] = qstrdup( args[i].toStdString().c_str() );
    }

    argv[args.count()] = nullptr;

    m_socket->flush();
    int socket_fd = static_cast<int>(m_socket->socketDescriptor());

    pid_t pid = fork();
    if ( pid == -1 ) {
        qCritical() << "fork failed: " << strerror(errno);
        for (int i = 0; i < args.count(); i++) {
            delete[] argv[i];
        }
        delete[] argv;
        setError(SlaveShareFolderWithVM::ForkFailed);
        emit commandFailed();
        return;
    } else if ( pid == 0 ) {

        // Qt puts the socket in non-blocking mode, remove that.
        int status = fcntl(socket_fd, F_SETFL, fcntl(socket_fd, F_GETFL, 0) & ~O_NONBLOCK);

        if (status == -1){
          perror("calling fcntl");
          exit(101);
        }

        // Redirect our socket to stdin and stdout. Currently leaving stderr as it is,
        // which should result in any messages being sent to the app's console.

        close(0); // close stdin
        close(1); // close stdout
        //close(2); // close stderr

        dup( socket_fd ); // redirect stdin to socket
        dup( socket_fd ); // redirect stout to socket

        //dup( static_cast<int>(m_socket->socketDescriptor()) );
        execv( m_sftp_server_binary.toStdString().c_str(), argv );

        perror("execv failed");
        exit(100);
    } else {
        // Parent process
        qInfo() << "Started sftp-server with PID" << pid;
        g_sftpServerPids.insert(pid); // Track the child PID
    }

    m_socket->close();
    emit commandSuccessful();
#endif
#ifdef Q_OS_WIN32
    QVDNetworkReply *reply = qobject_cast<QVDNetworkReply*>(sender());
    if (!reply ) {
        qCritical() << "Not a QNetworkReply!";
        return;
    }

    // Use the single source of truth for the app's log dir (qvd-client-qt#79
    // Bug 3) instead of reconstructing it by hand with a stale literal.
    // getLogDir() returns Qt-style forward slashes; normalize to native
    // (backslash) separators since log_path is concatenated below with a
    // literal "\\sftp.log" and passed as a command-line argument to the
    // native win-sftp-server.exe child process -- mixing separators there
    // is the kind of thing that can trip up a native path parser.
    QString log_path = QDir::toNativeSeparators(PathTools::getLogDir());
    QDir dir = QDir::root();
    dir.mkpath(log_path);




    int http_code = reply->attribute(QNetworkRequest::Attribute::HttpStatusCodeAttribute).toInt();
    qInfo() << "Reply from the VM: " << http_code;

    if ( http_code != HTTP_SWITCHING_PROTOCOLS ) {
        qWarning() << "Non-successful result: " << http_code;
        emit commandFailed();
        return;
    }

    QStringList args;
    QString command_line;

    // Qt is annoying and won't release temporary files even when closed:
    // QTBUG-10856
    // Hack around it.
    QUuid random_id = QUuid::createUuid();
    QString random_filename = qgetenv("TEMP") + "\\qvdsocket-" + random_id.toString(QUuid::WithoutBraces);
    QFile socket_file(random_filename);

    socket_file.open(QIODevice::ReadWrite);


    args.append(m_sftp_server_binary);

    QString log_file = log_path + "\\sftp.log";

    if ( enableDebug() ) {
        // verbose logging
        args.append("-v");
    } else {
        // remove socket file
        args.append("-R");
    }

    args.append("-d");
    args.append(m_folder);

    args.append("-L");
    args.append(log_file);

    args.append("-F");
    args.append(random_filename);

    for( auto arg : args ) {
        QString tmp = arg;
        tmp = tmp.replace("\"", "\\\"");
        tmp = tmp.replace("\\", "\\\\");

        if ( tmp.contains(" ") || tmp.contains("\t")) {
            command_line += "\"" + tmp + "\" ";
        } else {
            command_line += tmp + " ";
        }
    }





    qInfo() << "Will run " << m_sftp_server_binary << " with args " << args;
    qInfo() << "Escaped: " << command_line;

    if (! QFileInfo::exists(m_sftp_server_binary)) {
        setError(SlaveShareFolderWithVM::BinaryNotFound);
        emit commandFailed();
        return;
    }

    auto info = QFileInfo(m_sftp_server_binary);
    if (!info.isExecutable()) {
        setError(SlaveShareFolderWithVM::BinaryNotExecutable);
        emit commandFailed();
        return;
    }

    if ( !QDir::setCurrent(m_folder) ) {
        setError(SlaveShareFolderWithVM::DirectoryNotFound);
        emit commandFailed();
        return;
    }

    PROCESS_INFORMATION processInfo;
    STARTUPINFOW        startupInfo;

    startupInfo.lpReserved = NULL;
    startupInfo.cb = sizeof(STARTUPINFO);
    startupInfo.lpDesktop = NULL;
    startupInfo.lpTitle = NULL;
    startupInfo.dwFlags = 0;
    startupInfo.cbReserved2 = 0;
    startupInfo.lpReserved2 = NULL;

    wchar_t *w_cmdline = new wchar_t[command_line.length() + 1];
    wchar_t *w_directory = new wchar_t[m_folder.length() + 1];

    std::memset(w_cmdline, 0, sizeof(*w_cmdline));
    std::memset(w_directory, 0, sizeof(*w_directory));

    command_line.toWCharArray(w_cmdline);
    m_folder.toWCharArray(w_directory);

    w_cmdline[command_line.length()] = 0;
    w_directory[m_folder.length()] = 0;

    BOOL create_ret =
            CreateProcessW(
                   NULL, w_cmdline,
                   NULL, // process handle not inheritable
                   NULL, // thread handle not inheritable
                   true, // inherit handles
                   NORMAL_PRIORITY_CLASS | CREATE_NO_WINDOW | CREATE_SUSPENDED, // creation flags
                   NULL, // use parent's environment
                   w_directory, // startup directory
                   &startupInfo,
                   &processInfo);

    if (!create_ret) {
        qCritical() << "CreateProcess failed: Error " << GetLastError();
        emit commandFailed();
        return;
    }

    SOCKET socket_handle = static_cast<SOCKET>(m_socket->socketDescriptor());

    // Qt makes the socket a non-blocking one, make it block again.
    u_long mode = 0;
    int sock_ret = ioctlsocket(socket_handle, FIONBIO, &mode);
    if ( sock_ret != NO_ERROR ) {
        qCritical() << "ioctlsocket failed: " << GetLastError();
        emit commandFailed();
        return;
    }


    WSAPROTOCOL_INFOW protocolInfo;
    std::memset(&protocolInfo, 0, sizeof(protocolInfo));

    int socket_error = WSADuplicateSocketW(socket_handle, processInfo.dwProcessId, &protocolInfo);
    if ( socket_error != 0 ) {
        qCritical() << "WSADuplicateSocketW failed: " << socket_error;
        emit commandFailed();
        return;
    }

    socket_file.write(reinterpret_cast<char*>(&protocolInfo), sizeof(protocolInfo));
    socket_file.flush();
    socket_file.close();

    DWORD resume_ret = ResumeThread(processInfo.hThread);
    if ( resume_ret == (DWORD)-1 ) {
        qCritical() << "Failed to resume thread " << processInfo.hThread << ", error " << GetLastError();
        emit commandFailed();
        return;
    }

    m_socket->close();
    emit commandSuccessful();
#endif
}

QDebug operator<<(QDebug d, const SlaveShareFolderWithVM &folder)
{
    d << "SlaveShareFolderWithVM(folder = " << folder.folder() << ")";
    return d;
}
