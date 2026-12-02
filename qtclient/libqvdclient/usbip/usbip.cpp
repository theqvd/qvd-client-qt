#include "usbip.h"
#include "helpers/pathtools.h"

#include <QDebug>
#include <QProcess>
#include <QRegularExpression>

#ifdef WIN32
#include <windows.h>
#include <processthreadsapi.h>
#include <shellapi.h>
#include <synchapi.h>
#include <WinUser.h>
#include <errhandlingapi.h>

// Named pipe exposed by the privileged QvdUsbHelper service.
static const wchar_t *QVD_USB_HELPER_PIPE = L"\\\\.\\pipe\\QvdUsbHelper";
// usbipd BUSID format (defense in depth; the service re-validates).
static const QRegularExpression QVD_BUSID_RE(QStringLiteral("^[0-9]+-[0-9]+(\\.[0-9]+)*$"));
#endif

UsbIp::UsbIp()
{
    m_usbip_binary = PathTools::findBin("usbipd");
    if ( m_usbip_binary.isEmpty() ) {
       qCritical() << "Failed to find usbip binary";
    }

}

UsbIp::~UsbIp()
{

}

bool UsbIp::unbindDevice(const USBDevice &dev) {
    return unbindDeviceByBusID(dev.busnum());
}

bool UsbIp::unbindDeviceByHardwareID(QString id)
{
#ifdef Q_OS_WIN
    return runElevated({"unbind", "--hardware-id", id}) == 0;
#else
    return false;
#endif
}

bool UsbIp::unbindDeviceByBusID(QString id)
{
#ifdef Q_OS_WIN
    // Preferred path: privileged helper service (no UAC prompt). Falls back to
    // the legacy elevated shell-out if the service is not installed/running.
    int svc = callHelperService(QStringLiteral("UNBIND"), id);
    if (svc != -1) {
        return svc == 0;
    }
    qInfo() << "QvdUsbHelper service unavailable, falling back to runElevated for unbind";
    return runElevated({"unbind", "--busid", id}) == 0;
#else
    return false;
#endif
}


quint16 UsbIp::getPort() const
{
    // TODO: Hardcoded for now
    return 3240;
}

bool UsbIp::bindDevice(const USBDevice &dev) {
    return bindDeviceByBusID(dev.busnum());
}

bool UsbIp::bindDeviceByHardwareID(QString id)
{
#ifdef Q_OS_WIN
    return runElevated({"bind", "--hardware-id", id}) == 0;
#else
    return false;
#endif
}

bool UsbIp::bindDeviceByBusID(QString id)
{
#ifdef Q_OS_WIN
    // Preferred path: privileged helper service (no UAC prompt). Falls back to
    // the legacy elevated shell-out if the service is not installed/running.
    int svc = callHelperService(QStringLiteral("BIND"), id);
    if (svc != -1) {
        return svc == 0;
    }
    qInfo() << "QvdUsbHelper service unavailable, falling back to runElevated for bind";
    return runElevated({"bind", "--busid", id}) == 0;
#else
    return false;
#endif
}





QProcess* UsbIp::createProcess()
{

    QProcess* proc = new QProcess(this);
#ifdef Q_OS_WIN
    proc->setProgram(m_usbip_binary);

    QObject::connect(proc, &QProcess::started, this, &UsbIp::processStarted);
    QObject::connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,  &UsbIp::processFinished);
    QObject::connect(proc, &QProcess::readyReadStandardError, this, &UsbIp::processStderrReady);
    QObject::connect(proc, &QProcess::readyReadStandardOutput, this, &UsbIp::processStdoutReady);
#endif

    return proc;
}


#ifdef WIN32
int UsbIp::callHelperService(const QString &op, const QString &busid)
{
    // Defense in depth: refuse to even talk to the service with a malformed
    // busid. The service validates again server-side.
    if (!QVD_BUSID_RE.match(busid).hasMatch()) {
        qWarning() << "Refusing to send malformed busid to helper service:" << busid;
        return -1; // treat as "no service", so caller may fall back
    }

    HANDLE pipe = INVALID_HANDLE_VALUE;
    // The service can be momentarily busy between instances; retry briefly.
    for (int attempt = 0; attempt < 5; ++attempt) {
        pipe = CreateFileW(QVD_USB_HELPER_PIPE, GENERIC_READ | GENERIC_WRITE,
                           0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe != INVALID_HANDLE_VALUE)
            break;
        DWORD gle = GetLastError();
        if (gle == ERROR_FILE_NOT_FOUND) {
            // Service not installed/running -> signal fallback.
            return -1;
        }
        if (gle == ERROR_PIPE_BUSY) {
            WaitNamedPipeW(QVD_USB_HELPER_PIPE, 2000);
            continue;
        }
        if (gle == ERROR_ACCESS_DENIED) {
            // Pipe exists but this user is not in the authorized group.
            qCritical() << "Access denied connecting to QvdUsbHelper pipe (not in authorized group?)";
            return -1;
        }
        qWarning() << "CreateFile on QvdUsbHelper pipe failed, gle=" << gle;
        return -1;
    }
    if (pipe == INVALID_HANDLE_VALUE)
        return -1;

    // Switch client handle to message mode to match the server pipe type.
    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

    QByteArray request = (op + " " + busid).toUtf8();
    DWORD written = 0;
    if (!WriteFile(pipe, request.constData(), (DWORD)request.size(), &written, nullptr)) {
        qWarning() << "WriteFile to QvdUsbHelper pipe failed, gle=" << GetLastError();
        CloseHandle(pipe);
        return -1;
    }

    char buf[128] = {0};
    DWORD read = 0;
    BOOL ok = ReadFile(pipe, buf, sizeof(buf) - 1, &read, nullptr);
    CloseHandle(pipe);
    if (!ok || read == 0) {
        qWarning() << "ReadFile from QvdUsbHelper pipe failed, gle=" << GetLastError();
        return -1;
    }
    buf[read] = '\0';
    QString reply = QString::fromUtf8(buf).trimmed();
    qInfo() << "QvdUsbHelper" << op << busid << "->" << reply;

    if (reply.startsWith("OK ")) {
        bool okNum = false;
        int code = reply.mid(3).trimmed().toInt(&okNum);
        return okNum ? code : 0;
    }
    // "ERR ..." -> report as a non-zero failure, but do NOT fall back to UAC:
    // the service is present and answered, a fallback would only re-prompt.
    return 1;
}

int UsbIp::runElevated(const QStringList &args)
{
#if !QVD_ENABLE_USBIP
    // This build must never show a UAC prompt (#119/#120/#121/#122), even if
    // usbipd-win/the QvdUsbHelper service happen to already be present on
    // this machine from another install. Refuse the elevated fallback
    // instead of calling ShellExecuteExW("runas", ...) below.
    qWarning() << "USBIP support disabled in this build (ENABLE_USBIP=OFF); refusing to prompt for elevation, args were:" << args.join(" ");
    return -1;
#else
    QString params = args.join(" ");

    DWORD retval = 0;

    qInfo() << "Running elevated: " << m_usbip_binary << params;

    wchar_t *wFile = new wchar_t[m_usbip_binary.length()+1];
    wchar_t *wParams = new wchar_t[params.length()+1];

    m_usbip_binary.toWCharArray(wFile);
    wFile[m_usbip_binary.length()] = 0;

    params.toWCharArray(wParams);
    wParams[params.length()] = 0;



    SHELLEXECUTEINFOW ShExecInfo = {0};
    ShExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
    ShExecInfo.fMask = SEE_MASK_NOCLOSEPROCESS;
    ShExecInfo.hwnd = NULL;
    ShExecInfo.lpVerb =  L"runas";
    ShExecInfo.lpFile = wFile;
    ShExecInfo.lpParameters = wParams;
    ShExecInfo.lpDirectory = NULL;
    ShExecInfo.nShow = SW_HIDE;
    ShExecInfo.hInstApp = NULL;
    BOOL ret = ShellExecuteExW(&ShExecInfo);
    if (ret) {
        WaitForSingleObject(ShExecInfo.hProcess,INFINITE);


        if (GetExitCodeProcess(ShExecInfo.hProcess, &retval)) {
            qInfo() << "Process terminated with code" << retval;
        } else {
            qCritical() << "Failed to get return code with status" << GetLastError();
            retval = (DWORD)-1;
        }

    } else {
        // ShellExecuteExW failed (e.g. UAC prompt refused): report failure, not exit code 0
        qCritical() << "Execution failed with status" << GetLastError();
        retval = (DWORD)-1;
    }

    qInfo() << "Elevated command done";
    delete[] wFile;
    delete[] wParams;
    return retval;
#endif // !QVD_ENABLE_USBIP
}



void UsbIp::processStarted()
{
        qInfo() << "USBIP started";
}

void UsbIp::processFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
        qInfo() << "USBIP exited with code " << exitCode << ", status " << exitStatus;
}

void UsbIp::processStderrReady()
{
    QProcess *usbip_process = dynamic_cast<QProcess*>(sender());

    const QString error = usbip_process->readAllStandardError();
    qInfo() << "USBIP ERR: " << error;
}

void UsbIp::processStdoutReady()
{
        QProcess *usbip_process = dynamic_cast<QProcess*>(sender());
        QByteArray data = usbip_process->readAllStandardOutput();
        qInfo() << "USBIP OUT: " << data;
}

#endif
