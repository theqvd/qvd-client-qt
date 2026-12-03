#include "shareusbdevice.h"

#include <sys/stat.h>
#include <sys/types.h>

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>
#include <QThread>
#include <QtGlobal>
#include <cstdlib>
#include <string>

#ifndef Q_OS_WIN
#include <fcntl.h>
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
#include "usbip/usbip.h"
#include "usbip/usbdevicelist.h"
#define strdup _strdup
#endif

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include <QtEndian>
#endif

#ifdef Q_OS_MACOS
#include "usbip/macos/qvdusbipdclient.h"
#include "usbip/macos/qvdusbservice.h"
#endif

#include <array>
#include <cstring>
#include <fstream>
#include <sstream>

// --- Common sysfs paths ---
static const QString SYSFS_USBIP_HOST = QStringLiteral("/sys/bus/usb/drivers/usbip-host");
static const QString SYSFS_USB_DEVICES = QStringLiteral("/sys/bus/usb/devices");

// Map USB speed string to numeric value as in Linux::USBIP
static int speed_to_int(const QString &speed_str) {
    if (speed_str == "1.5")
        return 1;
    else if (speed_str == "12")
        return 2;
    else if (speed_str == "480")
        return 3;
    else if (speed_str == "5000")
        return 5;
    else if (speed_str == "10000")
        return 6;
    else
        return 0;  // unknown
}

#ifndef Q_OS_WIN
// Helper to check setuid bit and invoke usbiphelper using PATH

// Check that the file is setuid and owned by root
static bool check_setuid_root(const QString &path) {
    struct stat st;
    if (stat(path.toLocal8Bit().constData(), &st) == 0) {
        bool is_setuid = (st.st_mode & S_ISUID);
        bool is_root = (st.st_uid == 0);
        if (!is_setuid) {
            qWarning() << "qvdusbiphelper is not setuid:" << path;
        }
        if (!is_root) {
            qWarning() << "qvdusbiphelper is not owned by root (uid=0):" << path << ", owner uid:" << st.st_uid;
        }
        return is_setuid && is_root;
    }
    return false;
}

static bool qvdusbiphelper_invoke(const QStringList &args) {
    QString helper_path = QStandardPaths::findExecutable("qvdusbiphelper");
    if (helper_path.isEmpty()) {
        qWarning() << "qvdusbiphelper not found in PATH";
        return false;
    }
    if (!check_setuid_root(helper_path)) {
        qWarning() << "qvdusbiphelper must be setuid and owned by root! Path:" << helper_path;
        return false;
    }
    QProcess proc;
    proc.start("qvdusbiphelper", args);
    proc.waitForFinished();
    QByteArray stdOut = proc.readAllStandardOutput();
    QByteArray stdErr = proc.readAllStandardError();
    if (proc.exitCode() != 0) {
        qWarning() << "qvdusbiphelper failed (" << helper_path << ") with exit code:" << proc.exitCode()
                   << ", stdout: <" << stdOut << ">, stderr: <" << stdErr << ">";
        return false;
    }
    qInfo() << "qvdusbiphelper exit code: 0, stdout: <" << stdOut << ">, stderr: <" << stdErr << ">";
    return true;
}

// Ensure required kernel modules are loaded (usbip-host) via usbiphelper
static bool load_kernel_modules() {
    if (!qvdusbiphelper_invoke(QStringList() << "--modprobe")) {
        qWarning() << "Failed to load kernel module usbip-host via qvdusbiphelper.";
        return false;
    }
    qInfo() << "usbip-host kernel module loaded successfully via qvdusbiphelper.";
    return true;
}

// Write a string to a sysfs file using usbiphelper
static bool writeSysfs(const QString &path, const QString &value) {
    bool result = qvdusbiphelper_invoke(QStringList() << "--write-to-sys" << path << value);
    qDebug() << "writeSysfs:" << path << " value:" << value << " result:" << result;
    return result;
}

// Read a string from a sysfs file
static QString readSysfs(const QString &path) {
    std::ifstream f(path.toStdString());
    if (!f.is_open()) {
        qWarning() << "Cannot open sysfs file for reading:" << path;
        return QString();
    }
    std::string line;
    std::getline(f, line);
    f.close();
    QString result = QString::fromStdString(line);
    qDebug() << "readSysfs:" << path << " value:" << result;
    return result;
}

// Check if a device is bound to any driver
static bool isUsbDeviceBound(const QString &busid) {
    QString driverPath = QString("%1/%2/driver").arg(SYSFS_USB_DEVICES, busid);
    return QFileInfo::exists(driverPath);
}

// Unbind from current driver if any
static bool unbindUsbDevice(const QString &busid) {
    QString driverPath = QString("%1/%2/driver").arg(SYSFS_USB_DEVICES, busid);
    if (!QFileInfo::exists(driverPath)) return true;  // Already unbound
    QString unbindPath = driverPath + "/unbind";
    return writeSysfs(unbindPath, busid);
}

// Release device if exported (usbip_status == 2)
static bool releaseUsbipDevice(const QString &busid) {
    // Primary (correct) location: usbip-host driver directory
    QString statusPathDriver = QString("%1/%2/usbip_status").arg(SYSFS_USBIP_HOST, busid);
    QString releasePathDriver = QString("%1/%2/usbip_release").arg(SYSFS_USBIP_HOST, busid);
    QString status = readSysfs(statusPathDriver).trimmed();
    if (status.isEmpty()) {
        // Fallback (legacy/mistaken) location under devices (older code path) just in case
        QString statusPathDev = QString("%1/%2/usbip_status").arg(SYSFS_USB_DEVICES, busid);
        QString releasePathDev = QString("%1/%2/usbip_release").arg(SYSFS_USB_DEVICES, busid);
        QString statusDev = readSysfs(statusPathDev).trimmed();
        if (!statusDev.isEmpty()) {
            status = statusDev;
            statusPathDriver = statusPathDev;
            releasePathDriver = releasePathDev;
        }
    }
    if (status == "2") {
        // Modern kernels (verified on 6.8, drivers/usb/usbip/stub_dev.c) have no
        // usbip_release attribute at all: the supported way to release an export
        // from the host side is writing "-1" to usbip_sockfd ("stub down" path),
        // which shuts the connection down, resets the device and returns
        // usbip_status to 1 while keeping it bound to usbip-host.
        if (QFileInfo::exists(releasePathDriver)) {
            qInfo() << "[QVD USBIP] Attempting release of exported device" << busid << "via" << releasePathDriver;
            if (!writeSysfs(releasePathDriver, "1")) {
                qWarning() << "[QVD USBIP] Failed to write usbip_release for" << busid << "at" << releasePathDriver;
                return false;
            }
        } else {
            QString sockfdPath = QString("%1/%2/usbip_sockfd").arg(SYSFS_USBIP_HOST, busid);
            qInfo() << "[QVD USBIP] usbip_release not present; releasing" << busid << "via" << sockfdPath << "= -1";
            if (!writeSysfs(sockfdPath, "-1")) {
                qWarning() << "[QVD USBIP] Failed to write -1 to usbip_sockfd for" << busid;
                return false;
            }
        }
    }
    return true;
}

// Add to match_busid
static bool addMatchBusid(const QString &busid) {
    QString matchPath = SYSFS_USBIP_HOST + "/match_busid";
    return writeSysfs(matchPath, "add " + busid);
}

// Bind to usbip-host
static bool bindUsbipHost(const QString &busid) {
    QString bindPath = SYSFS_USBIP_HOST + "/bind";
    return writeSysfs(bindPath, busid);
}

// Full bind logic (unbind, match_busid, bind)
static bool bindUsbipHostFull(const QString &busid) {
    if (isUsbDeviceBound(busid)) {
        if (!unbindUsbDevice(busid)) {
            qWarning() << "Failed to unbind device" << busid;
            return false;
        }
    }
    if (!addMatchBusid(busid)) {
        qWarning() << "Failed to add device to match_busid:" << busid;
        return false;
    }
    if (!bindUsbipHost(busid)) {
        qWarning() << "Failed to bind device to usbip-host:" << busid;
        return false;
    }
    return true;
}

// Helper: really clear a busid from the kernel match_busid table by writing it
// to /sys/bus/usb/drivers/usbip-host/rebind. The kernel then marks the entry
// STUB_BUSID_OTHER, reattaches the appropriate (original) driver through
// device_attach(), and deletes the table slot. Works from any entry state,
// including a poisoned STUB_BUSID_REMOV. This is the final step of the
// official `usbip unbind` tool. Only valid while the device is NOT bound to
// usbip-host (after unbind); returns ENODEV if the busid is not in the table.
static bool clearMatchBusidEntry(const QString &busid) {
    QString rebindPath = SYSFS_USBIP_HOST + "/rebind";
    return writeSysfs(rebindPath, busid);
}

// Check whether the kernel match_busid table currently lists this busid.
static bool matchBusidHasEntry(const QString &busid) {
    QString matchPath = SYSFS_USBIP_HOST + "/match_busid";
    std::ifstream f(matchPath.toStdString());
    if (!f.is_open()) return false;
    std::string token;
    while (f >> token) {
        if (QString::fromStdString(token) == busid) return true;
    }
    return false;
}

#endif

// --- End direct sysfs helpers ---

ShareUSBDevice::ShareUSBDevice(const USBDevice &device) : QVDSlaveCommand(nullptr) {
    m_busid = device.fullDevPath();
    m_expected_vid = quint16(device.vendorId());
    m_expected_pid = quint16(device.productId());
}

ShareUSBDevice::ShareUSBDevice(const QString &busid, const QString &expectedVidPid) : QVDSlaveCommand(nullptr) {
    m_busid = busid;
    const auto parts = expectedVidPid.split(QLatin1Char(':'));
    bool ok_vid = false;
    bool ok_pid = false;
    if (parts.size() == 2) {
        m_expected_vid = quint16(parts[0].toUInt(&ok_vid, 16));
        m_expected_pid = quint16(parts[1].toUInt(&ok_pid, 16));
    }
    if (!expectedVidPid.isEmpty() && !(ok_vid && ok_pid)) {
        qWarning() << "[QVD USBIP] Ignoring malformed expected vid:pid" << expectedVidPid << "for" << busid;
        m_expected_vid = m_expected_pid = 0;
    }
}

// Out of line: on macOS m_usbipd needs the complete QvdUsbipdClient type
ShareUSBDevice::~ShareUSBDevice() = default;

void ShareUSBDevice::captureOriginalDriver() {
    QString driverLink = QString("%1/%2/driver").arg(SYSFS_USB_DEVICES, m_busid);
    QFileInfo info(driverLink);
    if (info.exists()) {
        QString canonical = info.canonicalFilePath();
        QString driverName = QFileInfo(canonical).fileName();
        m_originalDriver = driverName;
        qInfo() << "[QVD USBIP] Captured original driver for" << m_busid << ":" << m_originalDriver;
    } else {
        qInfo() << "[QVD USBIP] No original driver bound for" << m_busid;
    }
}

void ShareUSBDevice::run() {
    // --- Linux/Unix implementation ---
#ifdef Q_OS_WIN
    // Como en macOS (el servicio qvd-usbipd lo comprueba): si se sabe que dispositivo se espera en este
    // busid (reconexion tras desenchufar, o seleccion por vid:pid), no se comparte otro que este ahora
    // en ese puerto.
    if (m_expected_vid != 0 || m_expected_pid != 0) {
        UsbDeviceList list;
        list.refreshBlocking();
        bool found = false;
        for (const auto &dev : list.getDevices()) {
            if (dev.busnum() != m_busid) continue;
            found = true;
            if (quint16(dev.vendorId()) != m_expected_vid || quint16(dev.productId()) != m_expected_pid) {
                qCritical().noquote() << QString::asprintf("[QVD USBIP] Device at %s is %04x:%04x, expected %04x:%04x; not sharing",
                                                           qPrintable(m_busid), dev.vendorId() & 0xffff, dev.productId() & 0xffff,
                                                           m_expected_vid, m_expected_pid);
                setError(ShareUSBDevice::BindFailed);
                emit commandFailed();
                return;
            }
        }
        if (!found) {
            qCritical() << "[QVD USBIP] No device at" << m_busid << "in usbipd state; not sharing";
            setError(ShareUSBDevice::BindFailed);
            emit commandFailed();
            return;
        }
    }
    UsbIp usbip;
    if (usbip.bindDeviceByBusID(m_busid)) {
        processFinished(0, QProcess::NormalExit);
    } else {
        qCritical() << "Failed to bind device" << m_busid << ", not sharing.";
        emit commandFailed();
    }
#elif defined(Q_OS_MACOS)
    // #141: ask the qvd-usbipd service (root, registered with SMAppService)
    // for this one device. It answers with one end of a socketpair already
    // attached to a USB/IP server that only serves this device; nothing
    // listens on any port. The device is taken from macOS lazily, when our
    // OP_REQ_IMPORT arrives (startUsbipForwarding()).
    const auto status = QvdUsbService::status();
    if (status != QvdUsbService::Status::Enabled) {
        qCritical() << "[QVD USBIP] USB service not available (" << QvdUsbService::statusName(status)
                    << "), not sharing" << m_busid;
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }
    m_usbipd = std::make_unique<QvdUsbipdClient>();
    QString error;
    m_usbip_fd = m_usbipd->exportDevice(m_busid, m_expected_vid, m_expected_pid, &error);
    if (m_usbip_fd < 0) {
        qCritical() << "[QVD USBIP] USB service refused to export" << m_busid << ":" << error;
        m_usbipd.reset();
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }
    m_exported = true;
    qInfo() << "[QVD USBIP] Phase 1: USB service exported" << m_busid << "(descriptor" << m_usbip_fd << ")";
    processFinished(0, QProcess::NormalExit);
#else
    if (!load_kernel_modules()) {
        setError(ShareUSBDevice::BinaryNotFound);
        emit commandFailed();
        return;
    }
    captureOriginalDriver();
    // Phase 0a: self-heal a stale/poisoned match_busid entry left over from a
    // previous share (or an interrupted `usbip unbind`). If the busid is still
    // listed but the device is not bound to usbip-host, the entry may be in
    // STUB_BUSID_ADDED (silently survives "del") or STUB_BUSID_REMOV (probe
    // rejects the busid forever, the qvd-client-qt#75 "second share fails"
    // symptom). Clearing it through the rebind attribute recovers both states
    // without reloading the module; we then re-add it cleanly below.
    if (matchBusidHasEntry(m_busid)) {
        QString driverLink = QString("%1/%2/driver").arg(SYSFS_USB_DEVICES, m_busid);
        QString currentDriver = QFileInfo(QFileInfo(driverLink).canonicalFilePath()).fileName();
        if (currentDriver != "usbip-host") {
            qInfo() << "[QVD USBIP] Phase 0a: Stale match_busid entry for" << m_busid
                    << "(current driver:" << currentDriver << "); clearing via rebind attribute";
            if (!clearMatchBusidEntry(m_busid)) {
                qWarning() << "[QVD USBIP] Phase 0a: Failed to clear stale match_busid entry for" << m_busid;
            }
        }
    }
    qInfo() << "[QVD USBIP] Phase 0: Releasing and unbinding device if needed for" << m_busid;
    if (!releaseUsbipDevice(m_busid)) {
        qWarning() << "[QVD USBIP] Phase 0: Failed to release device (usbip_release):" << m_busid;
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }
    if (!unbindUsbDevice(m_busid)) {
        qWarning() << "[QVD USBIP] Phase 0: Failed to unbind device before binding:" << m_busid;
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }
    qInfo() << "[QVD USBIP] Phase 1: Device binding requested for" << m_busid;
    if (!bindUsbipHostFull(m_busid)) {
        qWarning() << "[QVD USBIP] Phase 1: Failed to bind device to usbip-host:" << m_busid;
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    } else {
        qInfo() << "[QVD USBIP] Phase 1: Successfully bound device to usbip-host:" << m_busid;
    }
    qInfo() << "[QVD USBIP] Phase 2: Initiating HTTP protocol upgrade (POST /usbip)";
    QUrl url("http://localhost");
    url.setPath("/usbip");
    QNetworkRequest req = createRequest(url);
    req.setRawHeader("Connection", "Upgrade");
    req.setRawHeader("Upgrade", "qvd:usbip/1.0");
    QVDNetworkReply *ret = m_http->post(req, nullptr);
    connect(ret, &QVDNetworkReply::finished, this, &ShareUSBDevice::http_finished);
    connect(ret, &QVDNetworkReply::errorOccurred, this, [](QNetworkReply::NetworkError code) {
        qWarning() << "[QVD USBIP] Phase 2: HTTP request error code:" << code;
    });
#endif
}

#ifndef Q_OS_WIN
// Compare two sysfs paths for physical equality, resolving symlinks robustly
static bool sysfsPathsAreSame(const QString &path1, const QString &path2) {
    QFileInfo info1(path1);
    QFileInfo info2(path2);
    QString canon1 = info1.canonicalFilePath();
    QString canon2 = info2.canonicalFilePath();
    qDebug() << "[sysfsPathsAreSame] path1:" << path1 << ", canonical:" << canon1;
    qDebug() << "[sysfsPathsAreSame] path2:" << path2 << ", canonical:" << canon2;
    bool same = (canon1 == canon2);
    qDebug() << "[sysfsPathsAreSame] compare:" << canon1 << "vs" << canon2 << ":" << (same ? "SAME" : "DIFFERENT");
    return same;
}

// Export a USB device to a socket using sysfs, like Linux::USBIP Perl module
bool ShareUSBDevice::export_usbip_device_to_socket(const QString &busid, int sock_fd) {
    // Ensure FD is inheritable by kernel path: clear FD_CLOEXEC if set
    int flags = fcntl(sock_fd, F_GETFD);
    if (flags == -1) {
        qCritical() << "fcntl F_GETFD failed";
        return false;
    }
    if (flags & FD_CLOEXEC) {
        if (fcntl(sock_fd, F_SETFD, flags & ~FD_CLOEXEC) == -1) {
            qCritical() << "fcntl F_SETFD failed";
            return false;
        }
    }

    QString usbip_host_path = QFileInfo(SYSFS_USBIP_HOST).absoluteFilePath();
    QString driver_path = QString("%1/%2/driver").arg(SYSFS_USB_DEVICES, busid);
    qInfo() << "[QVD USBIP] Phase 3: Checking driver symlink: realpath=" << driver_path << ", expected=" << usbip_host_path;
    if (!sysfsPathsAreSame(driver_path, usbip_host_path)) {
        qCritical() << "Device" << busid << "is not bound to usbip-host driver (" << driver_path << ")";
        return false;
    }

    QString status_path = QString("%1/%2/usbip_status").arg(SYSFS_USBIP_HOST, busid);
    QFile status_file(status_path);
    if (!status_file.open(QIODevice::ReadOnly)) {
        qCritical() << "Cannot open" << status_path;
        return false;
    }
    QByteArray status_data = status_file.readAll();
    status_file.close();
    if (status_data.trimmed() != "1") {
        qCritical() << "Device" << busid << "is already in use (status:" << status_data.trimmed() << ")";
        return false;
    }

    QString sockfd_path = QString("%1/%2/usbip_sockfd").arg(SYSFS_USBIP_HOST, busid);
    if (!writeSysfs(sockfd_path, QString::number(sock_fd))) {
        qCritical() << "Failed to write socket fd to" << sockfd_path;
        return false;
    }
    qInfo() << "Device" << busid << "exported to socket fd" << sock_fd;
    m_exported = true;

    return true;
}
#endif

void ShareUSBDevice::processFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (exitCode != 0) {
        qWarning() << "Process finished with code " << exitCode << "; status " << exitStatus;
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }

    // Now do the protocol switch
    QUrl url("http://localhost");
    url.setPath("/usbip");

    QNetworkRequest req = createRequest(url);
    req.setRawHeader("Connection", "Upgrade");
    req.setRawHeader("Upgrade", "qvd:usbip/1.0");

    qInfo() << "[QVD USBIP] Phase 2: Sending POST /usbip HTTP upgrade request to VMA.";
    QVDNetworkReply *ret = m_http->post(req, nullptr);
    connect(ret, &QVDNetworkReply::finished, this, &ShareUSBDevice::http_finished);
}

void ShareUSBDevice::http_finished() {
    qInfo() << "[QVD USBIP] Phase 2: HTTP upgrade reply received. Ready to start USBIP protocol tunnel.";
#if defined(Q_OS_WIN)
    UsbIp usbip;
    connect(&m_usbip_socket, &QAbstractSocket::connected, this, &ShareUSBDevice::socketConnected);
    connect(&m_usbip_socket, &QAbstractSocket::errorOccurred, this, &ShareUSBDevice::socketError);
    qDebug() << "Connecting to Windows USBIP service on port" << usbip.getPort();
    m_usbip_socket.connectToHost("localhost", usbip.getPort());
#elif defined(Q_OS_MACOS)
    // QLocalSocket takes AF_UNIX stream descriptors as they are (QTcpSocket
    // would not), and is a QIODevice like the VMA socket, which is what the
    // shared handshake and SocketForwarder need.
    if (!m_usbip_local.setSocketDescriptor(m_usbip_fd)) {
        qCritical() << "[QVD USBIP] Could not use the USB service descriptor:" << m_usbip_local.errorString();
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }
    m_usbip_fd = -1;  // owned by m_usbip_local now
    startUsbipForwarding(m_usbip_local);
#else
    // --- Linux/Unix: Export device to socket using sysfs ---
    int sock_fd = static_cast<int>(m_socket->socketDescriptor());
    // Ensure the USBIP socket is on fd 0, as expected by the server
    if (sock_fd != 0) {
        if (dup2(sock_fd, 0) == -1) {
            qWarning() << "[QVD USBIP] dup2 failed:" << strerror(errno);
            setError(ShareUSBDevice::BindFailed);
            emit commandFailed();
            return;
        }
        qInfo() << "[QVD USBIP] Duplicated socket fd " << sock_fd << " to 0 for USBIP protocol handoff.";
    }

    qInfo() << "[QVD USBIP] Phase 3: Exporting device to socket via sysfs.";
    if (!export_usbip_device_to_socket(m_busid, sock_fd)) {
        qWarning() << "[QVD USBIP] Phase 3: Failed to export device to socket.";
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }
    if (!sendDeviceInfo(sock_fd)) {
        qWarning() << "[QVD USBIP] Phase 3: Failed to prepare/send device info line.";
        setError(ShareUSBDevice::BindFailed);
        emit commandFailed();
        return;
    }

    // From this point on the kernel usbip-host stub owns the connection: it
    // took its own reference to the socket when we wrote the descriptor to
    // usbip_sockfd (stub_dev.c, sockfd_lookup()), and fd 0 (dup2'd above)
    // keeps the file open in this process, so closing the Qt-side descriptor
    // does NOT shut the TCP connection down. It does, however, stop the Qt
    // event loop from issuing 1-byte reads on the descriptor: with the
    // socket still open, QTcpSocket's read notifier keeps firing on every
    // incoming USBIP packet and races the stub's rx kernel thread for the
    // protocol bytes (observed live via strace: repeated read(fd, ..., 1)
    // after the handoff). When Qt loses the race the read returns EAGAIN and
    // nothing happens, but when it wins it steals a byte, desyncs the USBIP
    // stream, and the stub tears the whole export down a few seconds later
    // ("usbip_core: unknown command" + "usbip-host: recv invalid request" +
    // "shutdown sockfd", reproduced on kernel 6.8). This is the same
    // swallowed-byte family as issue #66, on the kernel-consumer flavor of
    // the handoff.
    qInfo() << "[QVD USBIP] Phase 3: Closing Qt-side socket descriptor; the kernel stub owns the connection now.";
    m_socket->close();

    emit commandSuccessful();
#endif
}

#ifndef Q_OS_WIN
// Helper: remove match_busid entry (best-effort). Kernel expects: "del <busid>".
//
// NOTE (kernel 6.8, drivers/usb/usbip/stub_main.c): "del" alone is NOT enough
// to remove an entry. On an entry in state STUB_BUSID_ADDED (device not bound)
// it is a silent no-op (returns success, name stays in the table); on an entry
// in STUB_BUSID_ALLOC (device still bound) it flips it to STUB_BUSID_REMOV,
// after which stub_probe() rejects the busid forever ("is not in match_busid
// table... skip!") and neither "add" nor "del" can recover it. The only
// userspace escape hatch is clearMatchBusidEntry() below.
static bool removeMatchBusid(const QString &busid) {
    QString matchPath = SYSFS_USBIP_HOST + "/match_busid";
    return writeSysfs(matchPath, "del " + busid);
}


// Helper: rebind to an original driver if still present in sysfs driver tree
static bool rebindToOriginalDriver(const QString &busid, const QString &driver) {
    if (driver.isEmpty() || driver == "usbip-host") return true;  // Nothing to do or original already usbip-host
    QString driverDir = QString("/sys/bus/usb/drivers/%1").arg(driver);
    if (!QFileInfo::exists(driverDir)) {
        qWarning() << "[QVD USBIP] Original driver" << driver << "no longer present; skipping rebind for" << busid;
        return true;  // not fatal
    }
    QString bindPath = driverDir + "/bind";
    if (!writeSysfs(bindPath, busid)) {
        qWarning() << "[QVD USBIP] Failed to rebind" << busid << "to original driver" << driver;
        return false;
    }
    qInfo() << "[QVD USBIP] Rebound" << busid << "to original driver" << driver;
    return true;
}
#endif

void ShareUSBDevice::stop() {
#if defined(Q_OS_MACOS)
    if (m_stopped) return;  // idempotent
    m_stopped = true;
    qInfo() << "[QVD USBIP] stop(): releasing" << m_busid;
    // The forwarder holds a reference to m_usbip_local, a member destroyed
    // before QObject deletes its children
    delete m_forwarder;
    m_forwarder = nullptr;
    m_usbip_local.abort();
    if (m_usbip_fd >= 0) {
        ::close(m_usbip_fd);
        m_usbip_fd = -1;
    }
    if (m_usbipd) {
        QString error;
        if (m_exported && !m_usbipd->release(m_busid, &error)) {
            // Usual when the usbip session already ended (the service then
            // released it by itself)
            qInfo() << "[QVD USBIP] stop(): release of" << m_busid << ":" << error;
        }
        m_usbipd.reset();  // closing the XPC connection releases whatever is left
    }
    return;
#elif defined(Q_OS_WIN)
    if (m_stopped) return;  // idempotent
    m_stopped = true;
    qInfo() << "[QVD USBIP] stop(): Unbinding device" << m_busid;
    UsbIp usbip;
    if (!usbip.unbindDeviceByBusID(m_busid)) {
        // Best-effort: leaving the device bound only means a future reconnect
        // re-binds it (now UAC-free via the helper service), not a hard failure.
        qWarning() << "[QVD USBIP] stop(): Failed to unbind device" << m_busid;
    } else {
        qInfo() << "[QVD USBIP] stop(): Unbound device" << m_busid;
    }
    return;
#else
    if (m_stopped) return;  // idempotent
    m_stopped = true;
    qInfo() << "[QVD USBIP] stop(): Cleaning up USBIP export for" << m_busid;

    // 1. If exported, attempt release (writes to usbip_release)
    if (m_exported) {
        if (!releaseUsbipDevice(m_busid)) {
            qWarning() << "[QVD USBIP] stop(): Failed to release exported device" << m_busid;
        } else {
            qInfo() << "[QVD USBIP] stop(): Released device" << m_busid;
        }
    }

    // 2. Unbind from usbip-host (if still bound)
    if (!unbindUsbDevice(m_busid)) {
        qWarning() << "[QVD USBIP] stop(): Unbind from usbip-host failed (device might already be unbound)" << m_busid;
    } else {
        qInfo() << "[QVD USBIP] stop(): Unbound device from current driver" << m_busid;
    }

    // 3. Remove match_busid entry ("del" is a kernel no-op on an unbound entry,
    //    kept only to mirror the official `usbip unbind` sequence)
    if (!removeMatchBusid(m_busid)) {
        qWarning() << "[QVD USBIP] stop(): Failed to remove match_busid entry for" << m_busid;
    } else {
        qInfo() << "[QVD USBIP] stop(): Removed match_busid entry for" << m_busid;
    }

    // 4. Really clear the table slot and reattach the original driver through
    //    the kernel (drivers/usbip-host/rebind -> device_attach + slot delete).
    //    Without this, the entry stays in STUB_BUSID_ADDED and usbip-host will
    //    silently re-capture the device on the next replug/reset.
    if (clearMatchBusidEntry(m_busid)) {
        qInfo() << "[QVD USBIP] stop(): Cleared match_busid slot and reattached driver for" << m_busid;
    } else {
        qWarning() << "[QVD USBIP] stop(): rebind attribute write failed for" << m_busid
                   << "; falling back to direct bind to original driver" << m_originalDriver;
        // Fallback: bind the original driver directly (leaves the table entry
        // behind, but at least returns the device to local use)
        if (!rebindToOriginalDriver(m_busid, m_originalDriver)) {
            qWarning() << "[QVD USBIP] stop(): Rebind to original driver failed for" << m_busid << ", driver=" << m_originalDriver;
        }
    }
    qInfo() << "[QVD USBIP] stop(): Completed cleanup for" << m_busid;
#endif
}

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)

// #125: real USB/IP wire-protocol handshake against usbipd-win, needed
// *before* raw-forwarding the socket. usbipd-win's local port is a genuine
// USB/IP-over-TCP server (OP_REQ_IMPORT/OP_REP_IMPORT), unlike the sysfs/
// kernel handoff used on Linux. The server-side helper on the VM
// (qvd-vma-slaveserver-usbip-aux) doesn't speak that protocol itself: it
// expects a plain "<devid> <speed>\n" text line up front (exactly what
// Linux's sendDeviceInfo() already sends, computed from sysfs busnum/devnum/
// speed) and then treats the rest of the socket as raw USB/IP data. Without
// this handshake that line was never sent on Windows, so the server-side
// script blocked on its STDIN read forever -- see #125 for how this was
// found (empty vhci_hcd port table, no error visible client-side since the
// forwarder itself never fails).
//
// Struct layout below is usbip's wire-stable `struct usbip_usb_device`
// (SYSFS_PATH_MAX=256, SYSFS_BUS_ID_SIZE=32, all multi-byte fields network
// byte order): path[256] busid[32] busnum(4) devnum(4) speed(4) ... = 312
// bytes total after the 8-byte OP_REP_IMPORT header.
// macOS (#141): the same handshake against the qvd-usbipd session received
// over XPC instead of usbipd-win's TCP port.
static bool performUsbIpImportHandshake(QIODevice &sock, const QString &busid, quint32 *out_devid, quint32 *out_speed) {
    constexpr int kOpImportReqSize = 40;    // 2+2+4 header + 32 busid
    constexpr int kOpImportRepHdrSize = 8;  // version+code+status
    constexpr int kUsbipUsbDeviceSize = 312;

    QByteArray req(kOpImportReqSize, '\0');
    quint16 version = qToBigEndian<quint16>(0x0111);
    quint16 code = qToBigEndian<quint16>(0x8003);  // OP_REQ_IMPORT
    quint32 status = 0;
    memcpy(req.data(), &version, sizeof(version));
    memcpy(req.data() + 2, &code, sizeof(code));
    memcpy(req.data() + 4, &status, sizeof(status));
    QByteArray busidBytes = busid.toUtf8();
    memcpy(req.data() + 8, busidBytes.constData(), qMin(busidBytes.size(), 31));

    if (sock.write(req) != req.size() || !sock.waitForBytesWritten(5000)) {
        qWarning() << "[QVD USBIP] OP_REQ_IMPORT: failed to send request for" << busid;
        return false;
    }

    QByteArray hdr;
    // The reply usually arrives in one piece: read what is already buffered
    // before waiting, or waitForReadyRead() blocks on data that never comes.
    while (hdr.size() < kOpImportRepHdrSize) {
        if (sock.bytesAvailable() == 0 && !sock.waitForReadyRead(5000)) {
            qWarning() << "[QVD USBIP] OP_REP_IMPORT: timed out waiting for header";
            return false;
        }
        hdr += sock.read(kOpImportRepHdrSize - hdr.size());
    }
    quint32 repStatus;
    memcpy(&repStatus, hdr.constData() + 4, 4);
    repStatus = qFromBigEndian<quint32>(repStatus);
    if (repStatus != 0) {
        qWarning() << "[QVD USBIP] OP_REP_IMPORT: the USB/IP server rejected busid" << busid << "status" << repStatus;
        return false;
    }

    QByteArray body;
    while (body.size() < kUsbipUsbDeviceSize) {
        if (sock.bytesAvailable() == 0 && !sock.waitForReadyRead(5000)) {
            qWarning() << "[QVD USBIP] OP_REP_IMPORT: timed out waiting for device descriptor";
            return false;
        }
        body += sock.read(kUsbipUsbDeviceSize - body.size());
    }

    quint32 busnum, devnum, speed;
    memcpy(&busnum, body.constData() + 288, 4);
    memcpy(&devnum, body.constData() + 292, 4);
    memcpy(&speed, body.constData() + 296, 4);
    busnum = qFromBigEndian<quint32>(busnum);
    devnum = qFromBigEndian<quint32>(devnum);
    speed = qFromBigEndian<quint32>(speed);

    *out_devid = (busnum << 16) | devnum;
    *out_speed = speed;

    qInfo() << "[QVD USBIP] OP_REP_IMPORT ok for" << busid << ": busnum=" << busnum
            << "devnum=" << devnum << "speed=" << speed << "devid=" << *out_devid;
    return true;
}

void ShareUSBDevice::startUsbipForwarding(QIODevice &usbip) {
    quint32 devid = 0, speed = 0;
    if (!performUsbIpImportHandshake(usbip, m_busid, &devid, &speed)) {
        qCritical() << "[QVD USBIP] Import handshake failed for" << m_busid << "; not sharing.";
        emit commandFailed();
        return;
    }

    // Server-side (qvd-vma-slaveserver-usbip-aux) preamble line -- mirrors
    // Linux's sendDeviceInfo() exactly, see #125.
    QByteArray info = QByteArray::number(devid) + " " + QByteArray::number(speed) + "\n";
    if (m_socket->write(info) != info.size() || !m_socket->waitForBytesWritten(5000)) {
        qCritical() << "[QVD USBIP] Failed to send device info line to server for" << m_busid;
        emit commandFailed();
        return;
    }
    qInfo() << "[QVD USBIP] Device info line sent (devid=" << devid << ", speed=" << speed << ")";

    qDebug() << "Starting forwarder";
    m_forwarder = new SocketForwarder(this, usbip, *m_socket);
    emit commandSuccessful();
}

#endif

#ifdef Q_OS_WIN

void ShareUSBDevice::socketConnected() {
    qDebug() << "Connected to USBIP socket; performing OP_REQ_IMPORT handshake with usbipd-win";
    startUsbipForwarding(m_usbip_socket);
}

void ShareUSBDevice::socketError(QAbstractSocket::SocketError err) {
    qCritical() << "Failed to connect to USBIP socket," << err;
    emit commandFailed();
}

#endif

QString ShareUSBDevice::busId() const {
    return m_busid;
}

void ShareUSBDevice::setBusId(const QString &busid) {
    m_busid = busid;
}

QDebug operator<<(QDebug d, const ShareUSBDevice &dev) {
    d << "ShareUSBDevice(" << dev.busId() << ")";
    return d;
}

#ifndef Q_OS_WIN
    bool ShareUSBDevice::sendDeviceInfo(int sock_fd) {
        QString busnum_path = QString("%1/%2/busnum").arg(SYSFS_USBIP_HOST, m_busid);
        QString devnum_path = QString("%1/%2/devnum").arg(SYSFS_USBIP_HOST, m_busid);
        QString speed_path = QString("%1/%2/speed").arg(SYSFS_USBIP_HOST, m_busid);
        QString busnum_str = readSysfs(busnum_path).trimmed();
        QString devnum_str = readSysfs(devnum_path).trimmed();
        QString speed_str = readSysfs(speed_path).trimmed();
        bool ok1 = false, ok2 = false;
        int busnum = busnum_str.toInt(&ok1);
        int devnum = devnum_str.toInt(&ok2);
        if (!ok1 || !ok2) {
            qWarning() << "[QVD USBIP] Phase 3: Invalid busnum/devnum from sysfs:" << busnum_str << devnum_str;
            return false;
        }
        int devid = (busnum << 16) | devnum;
        int numeric_speed = speed_to_int(speed_str);
        int original_mapped_speed = numeric_speed;
        qInfo() << "[QVD USBIP] Phase 3: Device busnum=" << busnum
                << ", devnum=" << devnum
                << ", speed_str=" << speed_str
                << ", mapped_speed=" << original_mapped_speed
                << ", devid=" << devid
                << ", numeric_speed=" << numeric_speed;
        std::string info = std::to_string(devid) + " " + std::to_string(numeric_speed) + "\n";
        const char *buf = info.c_str();
        size_t total = info.size();
        size_t sent = 0;
        while (sent < total) {
            ssize_t n = ::write(sock_fd, buf + sent, total - sent);
            if (n > 0) {
                sent += static_cast<size_t>(n);
                continue;
            }
            if (n == -1 && errno == EINTR) continue;
            if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                QThread::msleep(1);
                continue;
            }
            return false;
        }
        qInfo() << "[QVD USBIP] Phase 3: Device info line sent (devid=" << devid << ", speed=" << numeric_speed << ")";
        return true;
    }
#endif
