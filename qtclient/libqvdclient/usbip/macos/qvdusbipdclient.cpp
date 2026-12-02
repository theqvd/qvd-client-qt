#include "qvdusbipdclient.h"

#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <unistd.h>
#include <xpc/xpc.h>

#include <QDebug>
#include <atomic>
#include <memory>
#include <cstring>

#include "qvd_usbipd_protocol.h"
#include "qvdusbipd_client_config.h"
#include "qvdusbservice.h"

namespace {

// Respuesta de una llamada: la escribe el manejador de XPC (en su cola) y la
// lee el llamante; compartida para que un manejador tardio (tras el tiempo
// maximo) no escriba en memoria ya liberada.
struct PendingReply {
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    xpc_object_t reply = nullptr;
    ~PendingReply() {
        if (reply != nullptr) xpc_release(reply);
        dispatch_release(done);
    }
};

xpc_connection_t conn(void *p) {
    return static_cast<xpc_connection_t>(p);
}

void setError(QString *error, const QString &msg) {
    if (error != nullptr) *error = msg;
}

}  // namespace

QvdUsbipdClient::QvdUsbipdClient() {
    if (QvdUsbService::devBuildRefused()) {
        return;  // development build signed with a team: no USB (logged once by devBuildRefused)
    }
    // PRIVILEGED: solo un LaunchDaemon del dominio del sistema puede servir
    // este nombre (no un agente de usuario que se haga pasar por el servicio).
    xpc_connection_t c = xpc_connection_create_mach_service(QVD_USBIPD_MACH_SERVICE, nullptr,
                                                            XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    xpc_connection_set_event_handler(c, ^(xpc_object_t ev) {
        if (ev == XPC_ERROR_PEER_CODE_SIGNING_REQUIREMENT) {
            qCritical() << "[qvd-usbipd] the USB service does not meet the code signing requirement; refusing it";
        }
    });
    if (xpc_connection_set_peer_code_signing_requirement(c, QVD_USBIPD_SERVICE_REQUIREMENT) != 0) {
        // Sin requisito no se habla con el servicio
        qCritical() << "[qvd-usbipd] could not set the code signing requirement of the USB service";
        xpc_connection_cancel(c);
        xpc_release(c);
        return;
    }
#if QVD_USBIPD_DEV_BUILD
    qWarning() << "[qvd-usbipd] DEVELOPMENT BUILD: the USB service is checked by identifier only:"
               << QVD_USBIPD_SERVICE_REQUIREMENT;
#endif
    xpc_connection_resume(c);
    m_conn = c;
}

QvdUsbipdClient::~QvdUsbipdClient() {
    if (m_conn != nullptr) {
        // Al cerrarse la conexion el servicio libera lo que exporto por ella
        xpc_connection_cancel(conn(m_conn));
        xpc_release(conn(m_conn));
    }
}

// Envia {cmd, busid[, vid, pid]} y espera la respuesta con tiempo maximo. Devuelve la
// respuesta con ok=true (hay que liberarla) o nullptr con *error relleno.
static xpc_object_t call(void *c, const char *cmd, const QString &busid, QString *error, bool *unreachable,
                         quint16 vid = 0, quint16 pid = 0) {
    *unreachable = false;
    if (c == nullptr) {
        setError(error, QStringLiteral("no connection to the QVD USB service"));
        return nullptr;
    }
    xpc_object_t msg = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_string(msg, QVD_USBIPD_KEY_CMD, cmd);
    if (!busid.isEmpty()) {
        xpc_dictionary_set_string(msg, QVD_USBIPD_KEY_BUSID, busid.toUtf8().constData());
    }
    if (vid != 0 || pid != 0) {
        xpc_dictionary_set_uint64(msg, QVD_USBIPD_KEY_VID, vid);
        xpc_dictionary_set_uint64(msg, QVD_USBIPD_KEY_PID, pid);
    }
    auto pending = std::make_shared<PendingReply>();
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    xpc_connection_send_message_with_reply(conn(c), msg, q, ^(xpc_object_t r) {
        pending->reply = xpc_retain(r);
        dispatch_semaphore_signal(pending->done);
    });
    xpc_release(msg);
    const int timeout_ms = strcmp(cmd, QVD_USBIPD_CMD_LIST) == 0 ? QvdUsbipdClient::LIST_TIMEOUT_MS
                                                                  : QvdUsbipdClient::TIMEOUT_MS;
    const dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, int64_t(timeout_ms) * int64_t(NSEC_PER_MSEC));
    if (dispatch_semaphore_wait(pending->done, deadline) != 0) {
        setError(error, QStringLiteral("timed out waiting for the QVD USB service (%1)").arg(cmd));
        *unreachable = true;  // launchd refuses to start it (e.g. the executable changed after an update)
        return nullptr;
    }
    xpc_object_t r = pending->reply;
    pending->reply = nullptr;
    if (xpc_get_type(r) != XPC_TYPE_DICTIONARY) {
        if (r == XPC_ERROR_PEER_CODE_SIGNING_REQUIREMENT) {
            setError(error, QStringLiteral("the QVD USB service does not meet the code signing requirement"));
        } else if (r == XPC_ERROR_CONNECTION_INVALID) {
            setError(error, QStringLiteral("the QVD USB service is not available (not registered or not approved)"));
            *unreachable = true;
        } else {
            setError(error, QStringLiteral("the QVD USB service closed the connection"));
        }
        xpc_release(r);
        return nullptr;
    }
    if (!xpc_dictionary_get_bool(r, QVD_USBIPD_KEY_OK)) {
        const char *e = xpc_dictionary_get_string(r, QVD_USBIPD_KEY_ERROR);
        setError(error, QString::fromUtf8(e != nullptr ? e : "?"));
        xpc_release(r);
        return nullptr;
    }
    return r;
}

static QString str(xpc_object_t d, const char *key) {
    const char *v = xpc_dictionary_get_string(d, key);
    return v != nullptr ? QString::fromUtf8(v) : QString();
}

bool QvdUsbipdClient::list(QList<Device> &out, QString *error) {
    out.clear();
    xpc_object_t r = call(m_conn, QVD_USBIPD_CMD_LIST, QString(), error, &m_unreachable);
    if (r == nullptr) return false;
    xpc_object_t arr = xpc_dictionary_get_value(r, QVD_USBIPD_KEY_DEVICES);
    const size_t n = arr != nullptr && xpc_get_type(arr) == XPC_TYPE_ARRAY ? xpc_array_get_count(arr) : 0;
    for (size_t i = 0; i < n; ++i) {
        xpc_object_t d = xpc_array_get_value(arr, i);
        if (xpc_get_type(d) != XPC_TYPE_DICTIONARY) continue;
        Device dev;
        dev.busid = str(d, QVD_USBIPD_KEY_BUSID);
        if (!qvd_usbipd_valid_busid(dev.busid.toUtf8().constData())) continue;
        dev.vid = quint16(xpc_dictionary_get_uint64(d, "vid"));
        dev.pid = quint16(xpc_dictionary_get_uint64(d, "pid"));
        dev.deviceClass = quint8(xpc_dictionary_get_uint64(d, "class"));
        dev.manufacturer = str(d, "manufacturer");
        dev.product = str(d, "product");
        dev.serial = str(d, "serial");
        dev.description = str(d, "description");
        dev.exportable = xpc_dictionary_get_bool(d, "exportable");
        dev.allowed = xpc_dictionary_get_bool(d, QVD_USBIPD_KEY_ALLOWED);
        dev.reason = str(d, QVD_USBIPD_KEY_REASON);
        dev.exported = xpc_dictionary_get_bool(d, "exported");
        out.append(dev);
    }
    xpc_release(r);
    return true;
}

int QvdUsbipdClient::exportDevice(const QString &busid, quint16 vid, quint16 pid, QString *error) {
    if (!qvd_usbipd_valid_busid(busid.toUtf8().constData())) {
        setError(error, QStringLiteral("invalid USB bus id: %1").arg(busid));
        return -1;
    }
    xpc_object_t r = call(m_conn, QVD_USBIPD_CMD_EXPORT, busid, error, &m_unreachable, vid, pid);
    if (r == nullptr) return -1;
    const int fd = xpc_dictionary_dup_fd(r, QVD_USBIPD_KEY_FD);
    xpc_release(r);
    if (fd < 0) {
        setError(error, QStringLiteral("the QVD USB service did not send a descriptor"));
        return -1;
    }
    // xpc_dictionary_dup_fd does not set close-on-exec: without it every process the client starts (nxproxy,
    // pulseaudio, the X server...) would inherit the USB/IP session of the device.
    if (fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC) != 0) {
        setError(error, QStringLiteral("could not set close-on-exec on the USB descriptor"));
        close(fd);
        return -1;
    }
    return fd;
}

bool QvdUsbipdClient::release(const QString &busid, QString *error) {
    if (!qvd_usbipd_valid_busid(busid.toUtf8().constData())) {
        setError(error, QStringLiteral("invalid USB bus id: %1").arg(busid));
        return false;
    }
    xpc_object_t r = call(m_conn, QVD_USBIPD_CMD_RELEASE, busid, error, &m_unreachable);
    if (r == nullptr) return false;
    xpc_release(r);
    return true;
}
