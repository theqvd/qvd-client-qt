#ifndef QVDUSBIPDCLIENT_H
#define QVDUSBIPDCLIENT_H

// Cliente XPC del servicio qvd-usbipd de macOS (#141). Protocolo en
// qtclient/privileged/macos-usbipd/qvd_usbipd_protocol.h.
//
// Cada instancia es una conexion XPC con el servicio. Lo que se exporta por
// una conexion es de esa conexion: el servicio lo libera al pedirlo (release)
// o al cerrarse la conexion (destructor), lo que llegue antes.
//
// La conexion exige que el servicio sea un LaunchDaemon del dominio del
// sistema (XPC_CONNECTION_MACH_SERVICE_PRIVILEGED) y que cumpla el requisito
// de firma QVD_USBIPD_SERVICE_REQUIREMENT (equipo de Qindel e identificador
// com.theqvd.client.usb; en desarrollo solo el identificador).
//
// Todas las llamadas son sincronas, con un tiempo maximo (TIMEOUT_MS).

#include <QList>
#include <QString>

class QvdUsbipdClient {
   public:
    static constexpr int TIMEOUT_MS = 10000;
    // "list" con el servicio sano tarda unos 0,3 s, arranque del servicio incluido: si en 3 s no contesta, launchd no
    // lo arranca (p. ej. falta aprobarlo otra vez tras actualizar) y no merece la pena esperar los 10 s de TIMEOUT_MS
    static constexpr int LIST_TIMEOUT_MS = 3000;

    struct Device {
        QString busid;  // "<bus>-<puerto>[.<puerto>]*", p. ej. "2-1.4.6"
        quint16 vid = 0;
        quint16 pid = 0;
        quint8 deviceClass = 0;
        QString manufacturer;
        QString product;
        QString serial;
        QString description;
        bool exportable = false;  // false: no se puede (hub)
        bool allowed = false;     // false: la politica del servicio lo deniega (motivo en reason)
        QString reason;           // QVD_USBIPD_REASON_*: por que se deniega (o que permitio el administrador)
        bool exported = false;
    };

    QvdUsbipdClient();
    ~QvdUsbipdClient();
    QvdUsbipdClient(const QvdUsbipdClient &) = delete;
    QvdUsbipdClient &operator=(const QvdUsbipdClient &) = delete;

    bool list(QList<Device> &out, QString *error);
    /**
     * Devuelve un descriptor (del llamante) ya conectado a una sesion usbip de ese dispositivo, o -1. Con vid/pid
     * distintos de 0, el servicio solo lo exporta si el dispositivo de ese busid es ese (el busid es un puerto).
     */
    int exportDevice(const QString &busid, quint16 vid, quint16 pid, QString *error);
    bool release(const QString &busid, QString *error);

    /** El ultimo fallo fue no poder conectar con el servicio o agotar el tiempo (no un rechazo de firma ni un error suyo). */
    bool unreachable() const { return m_unreachable; }

   private:
    bool m_unreachable = false;
    void *m_conn = nullptr;  // xpc_connection_t
};

#endif  // QVDUSBIPDCLIENT_H
