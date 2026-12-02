#include "qvdnetworkreply.h"

#include <QDebug>
#include <QIODevice>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QTcpSocket>

// Cabeceras con credenciales o claves de sesión: su valor no se escribe en el log.
static bool isSensitiveHeader(const QByteArray &name) {
    const QByteArray n = name.trimmed().toLower();
    // "auth-<hex>" son las cabeceras SSO con valores de variables de entorno en
    // base64 (ver qvdclient.cpp); se enmascaran junto a Authorization y la cookie.
    return n == "authorization" || n.startsWith("auth-") || n == "x-qvd-slave-key" || n == "x-qvd-nx-cookie"
           || n == "cookie" || n == "set-cookie";
}

QVDNetworkReply::QVDNetworkReply(QObject *parent, const QNetworkRequest &req, const QNetworkAccessManager::Operation op, [[maybe_unused]] QIODevice *data, QTcpSocket &socket)
    : QNetworkReply(parent), m_socket(socket), m_buffer_pos(0) {
    connect(&m_socket, SIGNAL(readyRead()), this, SLOT(readyRead()));

    QByteArray buf;

    switch (op) {
        case QNetworkAccessManager::Operation::HeadOperation:
            buf.append("HEAD ");
            break;
        case QNetworkAccessManager::Operation::GetOperation:
            buf.append("GET ");
            break;
        case QNetworkAccessManager::Operation::PutOperation:
            buf.append("PUT ");
            break;
        case QNetworkAccessManager::Operation::PostOperation:
            buf.append("POST ");
            break;
        case QNetworkAccessManager::Operation::DeleteOperation:
            buf.append("DELETE ");
            break;
        case QNetworkAccessManager::Operation::CustomOperation:
            break;
        case QNetworkAccessManager::Operation::UnknownOperation:
            break;
    }

    buf.append(req.url().path().toUtf8());

    if (req.url().query().length() > 0) {
        buf.append("?");
        buf.append(req.url().query().toUtf8());
    }

    buf.append(" HTTP/1.1\n");

    QByteArray log_buf = buf;  // copia para el log, sin credenciales
    for (auto hdr : req.rawHeaderList()) {
        buf.append(hdr);
        buf.append(": ");
        buf.append(req.rawHeader(hdr));
        buf.append("\n");
        log_buf.append(hdr);
        log_buf.append(isSensitiveHeader(hdr) ? QByteArray(": ********\n") : ": " + req.rawHeader(hdr) + "\n");
    }

    buf.append(("\n"));

    qInfo() << "REQUEST: " << log_buf;
    m_read_state = ReadState::HTTPResponse;
    socket.write(buf);
}

// Read the status line / header section one byte at a time, accumulating
// into m_line until a full line (terminated by '\n') is available.
//
// This is deliberately byte-wise instead of canReadLine()/readLine():
// after a "101 Switching Protocols" response the socket carries a foreign
// protocol whose consumer may be a forked child process (sftp-server) or
// the kernel (usbip) that only inherits the file descriptor. Any bytes the
// QTcpSocket has already drained from the kernel socket buffer into its
// own userland buffer at that point are lost to that consumer (issue #66:
// the SSH_FXP_INIT packet that sshfs sends right after the 101 was being
// swallowed, deadlocking the SFTP session and hanging every I/O operation
// on the mounted share). Combined with QTcpSocket::setReadBufferSize(1)
// on upgrade-capable sockets (see QVDSlaveClient), reading byte-by-byte
// guarantees Qt's buffer is empty exactly when the header terminator is
// consumed, so everything after it is still in the kernel buffer when the
// descriptor is handed over.
bool QVDNetworkReply::readLineBuffered() {
    char c;
    while (m_socket.read(&c, 1) == 1) {
        m_line.append(c);
        if (c == '\n')
            return true;
    }
    // Incomplete line; wait for the next readyRead().
    return false;
}

void QVDNetworkReply::readyRead() {
    QByteArray data;

    qInfo() << "readyRead()";
    while (m_read_state != ReadState::SwitchedProtocol) {
        switch (m_read_state) {
            case ReadState::Idle:
                if (m_socket.bytesAvailable() == 0)
                    return;
                data = m_socket.readAll();
                qCritical() << "Received" << data.length() << "byte(s) from socket when not expecting any!";
                break;
            case ReadState::HTTPResponse: {
                //./src/network/access/qnetworkreplyhttpimpl.cpp parseHttpOptionHeader ?

                if (!readLineBuffered())
                    return;

                data = m_line;
                m_line.clear();
                qInfo() << "Received HTTP response: " << data;

                if (!data.startsWith("HTTP/1.1 ")) {
                    qCritical() << "Not HTTP 1.1!";
                    m_read_state = ReadState::Error;
                    return;
                }

                QList<QByteArray> parts = data.split(' ');
                for (auto part : parts) {
                    qInfo() << "PART: " << part;
                }

                bool ok = false;
                int code = parts[1].toInt(&ok);

                this->setAttribute(QNetworkRequest::Attribute::HttpStatusCodeAttribute, code);
                this->setAttribute(QNetworkRequest::Attribute::HttpReasonPhraseAttribute, parts[2]);
                // setErrorString(parts[2]);

                m_read_state = ReadState::Headers;

            } break;
            case ReadState::Headers:
                if (!readLineBuffered())
                    return;

                data = m_line;
                m_line.clear();
                if (data == "\r\n") {
                    qInfo() << "End of HTTP headers";

                    int status_code = attribute(QNetworkRequest::Attribute::HttpStatusCodeAttribute).toInt();
                    if (status_code == 102) {
                        // HTTP processing
                        m_read_state = ReadState::HTTPResponse;
                        emit processing();
                    } else if (status_code == 101) {
                        // HTTP switching protocols
                        m_read_state = ReadState::SwitchedProtocol;

                        // The socket isn't ours anymore
                        disconnect(&m_socket, nullptr, this, nullptr);

                        // Everything the peer sent after the header block
                        // belongs to the upgraded protocol and must still be
                        // sitting in the kernel socket buffer, NOT in Qt's
                        // userland buffer, because the consumer of the
                        // upgraded protocol may be a forked process that only
                        // inherits the descriptor (issue #66). With
                        // setReadBufferSize(1) plus byte-wise header parsing
                        // this cannot happen; scream if it ever does.
                        if (m_socket.bytesAvailable() > 0) {
                            qCritical() << "QVDNetworkReply:" << m_socket.bytesAvailable()
                                        << "byte(s) of upgraded-protocol data were drained into the"
                                        << "QTcpSocket buffer and will never reach a forked consumer"
                                        << "of this socket (issue #66)";
                        }

                        emit finished();
                    } else {
                        m_read_state = ReadState::Body;
                    }
                } else {
                    if (!isSensitiveHeader(data.left(data.indexOf(':'))))
                        qInfo() << "Received HTTP header: " << data;
                    QByteArray key;
                    QByteArray value;

                    for (int i = 0; i < data.length(); i++) {
                        if (data.at(i) == ':') {
                            key = data.mid(0, i);
                            value = data.mid(i + 1).trimmed();  // Whitespace after the ':' is not part of the value

                            // Remove line endings from value
                            while (value.endsWith('\r') || value.endsWith('\n'))
                                value.chop(1);

                            qInfo() << "Key = " << key << "; value = " << (isSensitiveHeader(key) ? QByteArray("********") : value);

                            break;
                        }
                    }

                    if (key.length()) {
                        setRawHeader(key, value);
                    } else {
                        qCritical() << "Parse error";
                        m_read_state = ReadState::Error;
                    }

                    //					QList<QByteArray> parts = data.split(':');
                    //	/				data.
                    //					if (parts.count() != 2) {
                    //						qCritical() << "Parse error";
                    //						m_read_state = ReadState::Error;
                    //						return;
                    //					}
                    //
                    //				setRawHeader(parts[0], parts[1]);
                }

                break;
            case ReadState::Body:
                if (m_socket.bytesAvailable() == 0)
                    return;
                data = m_socket.readAll();
                m_buffer.append(data);
                qInfo() << "Received HTTP body data: " << data;

                if (m_buffer.length() == header(QNetworkRequest::ContentLengthHeader).toInt()) {
                    qInfo() << "HTTP download complete";
                    m_read_state = ReadState::Idle;
                    setOpenMode(OpenModeFlag::ReadOnly);
                    emit finished();
                }

                break;
            case ReadState::SwitchedProtocol:
                // Nothing, the socket isn't ours anymore.
                break;
            case ReadState::Error:
                if (m_socket.bytesAvailable() == 0)
                    return;
                data = m_socket.readAll();  // Drain, so the loop makes progress
                qCritical() << "Received data from socket during error state!";
                // Gracefully handle: emit finished and close
                setOpenMode(OpenModeFlag::NotOpen);
                emit finished();
                break;
        }
    }
}

void QVDNetworkReply::abort() {
    m_read_state = ReadState::Idle;
}

void QVDNetworkReply::close() {
    m_read_state = ReadState::Idle;
}

qint64 QVDNetworkReply::bytesAvailable() const {
    return m_buffer.length() - m_buffer_pos;
}

qint64 QVDNetworkReply::readData(char *data, qint64 maxlen) {
    Q_ASSERT(m_buffer.length() >= m_buffer_pos);

    qint64 bytes_read = qMin(m_buffer.length() - m_buffer_pos, maxlen);

    memcpy(data, m_buffer.data() + m_buffer_pos, bytes_read);
    m_buffer_pos += bytes_read;

    // Free the buffer once we're done reading
    if (m_buffer_pos == m_buffer.length()) {
        m_buffer.clear();
        m_buffer_pos = 0;
    }

    return bytes_read;
}

bool QVDNetworkReply::isSequential() const {
    // Non-sequential requires ability to seek
    return true;
}
