#ifndef QVDUSBSERVICE_H
#define QVDUSBSERVICE_H

// Registro del servicio USB qvd-usbipd de macOS (#141) con SMAppService.daemon.
// El servicio va dentro de la app (Contents/Library/LaunchDaemons/
// com.theqvd.client.usb.plist, BundleProgram Contents/MacOS/qvd-usbipd) y el
// usuario lo aprueba una vez en Ajustes del Sistema > General > Items de inicio
// (o IT por MDM). Solo en builds con QVD_ENABLE_USB_MACOS=1 (build-portable.sh).

#include <QString>

#include "qvdclient_global.h"

namespace QvdUsbService {

enum class Status {
    NotBundled,        // la app no lleva el servicio (build sin USB)
    UnsupportedOS,     // macOS < 13.3 (el servicio usa std::format)
    NotRegistered,
    RequiresApproval,  // registrado, falta que el usuario lo permita en Ajustes
    Enabled,
    NotFound,          // SMAppService no encuentra el plist (app danada)
};

/**
 * Build de desarrollo del USB (QVD_USBIPD_DEV_SERVICE_ID: el servicio se reconoce solo por su identificador)
 * firmado con un equipo, es decir, distribuible: el USB queda desactivado (NotBundled) y se avisa en el log.
 * Los builds de desarrollo solo se firman ad-hoc.
 */
LIBQVDCLIENT_EXPORT bool devBuildRefused();
/** La app lleva el servicio y el macOS lo puede ejecutar (si no, no se ofrece USB). */
LIBQVDCLIENT_EXPORT bool isAvailable();
LIBQVDCLIENT_EXPORT Status status();
LIBQVDCLIENT_EXPORT const char *statusName(Status s);
/**
 * Registra el servicio si hace falta. Devuelve el estado resultante. Si el
 * registro falla, *error tiene el motivo (p. ej. "Operation not permitted"
 * mientras falta la aprobacion; tambien justo tras darlo de baja: reintentar).
 */
LIBQVDCLIENT_EXPORT Status registerService(QString *error);
/** Da de baja el servicio (para la desinstalacion). true si queda sin registrar. */
LIBQVDCLIENT_EXPORT bool unregisterService(QString *error);
/** Abre Ajustes del Sistema > General > Items de inicio. */
LIBQVDCLIENT_EXPORT void openSystemSettings();

}  // namespace QvdUsbService

#endif  // QVDUSBSERVICE_H
