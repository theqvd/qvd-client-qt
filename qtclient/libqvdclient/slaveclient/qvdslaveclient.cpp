#include "qvdslaveclient.h"

#include <QException>
#include <QTcpSocket>
#include <QHostAddress>
#include <QDebug>

#include "commands/connectaudio.h"
#include "commands/shareusbdevice.h"
#include "commands/slavesharefolderwithvm.h"
#include "usbip/usbdevice.h"

QVDSlaveClient::QVDSlaveClient(quint16 port, const QString &slave_key) : QObject() {
    m_port = port;
    m_slave_key = slave_key;

    connect(&m_socket, &QTcpSocket::connected, this, &QVDSlaveClient::socket_connected);
    // Without this, a failed connection to nxproxy leaves no trace and the command hangs forever.
    connect(&m_socket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError e) {
        qWarning() << "Slave socket error" << e << m_socket.errorString() << "port" << m_port;
    });

    // Cap Qt's internal read buffering on the slave socket to a single byte.
    //
    // Slave commands upgrade the connection (HTTP 101) and then hand the raw
    // socket descriptor over to a consumer outside this process: a forked
    // sftp-server for shared folders, or the usbip kernel driver for USB
    // redirection. Those consumers only inherit the *kernel* socket; any
    // bytes that QTcpSocket has already drained from the kernel buffer into
    // its own userland buffer at handover time are silently lost to them.
    //
    // With the default (unlimited) buffer, Qt reads the kernel buffer dry on
    // every readyRead, so when the first bytes of the upgraded protocol
    // arrive together with (or shortly after) the 101 response — e.g. the
    // SSH_FXP_INIT packet that the VM-side sshfs sends right after the 101 —
    // they end up inside Qt's buffer and the SFTP session deadlocks: the
    // share appears mounted but every I/O operation on it hangs forever.
    // This is issue #66 ("Problem sharing more than one folder in Linux
    // sometimes hangs"): with several folders the event loop is busy with
    // one command while the other's 101+SFTP bytes pile up in the kernel
    // and get drained together.
    //
    // With a 1-byte cap, at most one byte is ever buffered in Qt, and
    // QVDNetworkReply's byte-wise header parsing consumes it immediately,
    // so at the moment the header terminator is parsed (and the descriptor
    // is handed over, synchronously) the kernel buffer still holds every
    // byte of the upgraded protocol. The slave connection only ever carries
    // tiny HTTP header exchanges before the upgrade, so the performance
    // impact is negligible.
    m_socket.setReadBufferSize(1);

    // nxproxy listens on IPv4 only (tcp:localhost); on macOS "localhost" resolves to ::1 first.
    m_socket.connectToHost(QHostAddress(QHostAddress::LocalHost), m_port);
}

QVDSlaveClient::~QVDSlaveClient() {
    if (m_command != nullptr) {
        m_command->stop();
        m_command->deleteLater();
    }
}

quint16 QVDSlaveClient::port() const {
    return m_port;
}

QString QVDSlaveClient::slaveKey() const {
    return m_slave_key;
}

void QVDSlaveClient::socket_connected() {
    qInfo() << "Slave socket connected" << m_socket.localAddress().toString() << m_socket.localPort() << "->" << m_socket.peerAddress().toString() << m_socket.peerPort();
    runCommand();
}

void QVDSlaveClient::command_successful() {
    emit commandSuccessful(*m_command);
    // emit finished();
}

void QVDSlaveClient::command_failed() {
    emit commandFailed(*m_command);
    emit finished();
}

void QVDSlaveClient::setupSignals(QVDSlaveCommand *cmd) {
    connect(cmd, &QVDSlaveCommand::commandSuccessful, this, &QVDSlaveClient::command_successful);
    connect(cmd, &QVDSlaveCommand::commandFailed, this, &QVDSlaveClient::command_failed);
}

void QVDSlaveClient::runCommand() {
    if (m_socket.state() == QAbstractSocket::ConnectedState && m_command && !m_command_executed) {
        m_command_executed = true;

        m_command->init(&m_socket, m_slave_key);
        m_command->run();
    }
}

void QVDSlaveClient::stopCommand() {
    if (m_command != nullptr) {
        m_command->stop();
    }
}

void QVDSlaveClient::shareFolderWithVM(const QString &local_path) {
    if (m_command != nullptr) {
        throw BusyException();
    }

    m_command = new SlaveShareFolderWithVM(local_path);
    setupSignals(m_command);
    runCommand();
}

void QVDSlaveClient::mountVMFolder([[maybe_unused]] const QString &remote_path, [[maybe_unused]] const QString &local_mountpoint) {
}

void QVDSlaveClient::shareUsbWithVM(const USBDevice &device) {
    if (m_command != nullptr) {
        throw BusyException();
    }

    m_command = new ShareUSBDevice(device);
    setupSignals(m_command);
    runCommand();
}

void QVDSlaveClient::shareUsbBusIdWithVM(const QString &busid, const QString &expectedVidPid) {
    if (m_command != nullptr) {
        throw BusyException();
    }
    m_command = new ShareUSBDevice(busid, expectedVidPid);
    setupSignals(m_command);
    runCommand();
}

void QVDSlaveClient::openFileOnVM([[maybe_unused]] const QString &remote_relative_path) {
}

void QVDSlaveClient::connectCompressedAudio(quint16 audio_port, bool microphone) {
    if (m_command != nullptr) {
        throw BusyException();
    }

    auto *audio_command = new ConnectAudio(audio_port);
    audio_command->setMicrophone(microphone);
    m_command = audio_command;
    setupSignals(m_command);
    runCommand();
}
