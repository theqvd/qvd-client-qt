// Protocolo XPC entre el cliente QVD (o la sonda de prueba) y el servicio
// qvd-usbipd de macOS. Lo comparten el servicio, la sonda y libqvdclient
// (usbip/macos/qvdusbipdclient.cpp).
//
// Cada peticion es un diccionario XPC con la clave "cmd" y la respuesta otro
// diccionario con "ok" (bool) y, si ok es false, "error" (cadena):
//   {cmd:"list"}                 -> {ok, devices:[{busid, vid, pid, class,
//                                    interfaces, description, manufacturer,
//                                    product, serial, exportable, allowed,
//                                    reason, exported}]}
//                                    allowed: la politica del servicio deja
//                                    exportarlo; reason: QVD_USBIPD_REASON_*
//                                    por el que se deniega (o que el
//                                    administrador permitio), "" si nada
//   {cmd:"export", busid:"2-1.4"[, vid, pid]}
//                                 -> {ok, fd}: extremo de un socketpair ya
//                                    conectado a una sesion usbip que solo
//                                    sirve ese dispositivo (OP_REQ_IMPORT).
//                                    Si la politica lo deniega: {ok:false,
//                                    error, reason}. Con vid y pid (uint64,
//                                    los dos o ninguno) el servicio comprueba
//                                    que el dispositivo de ese busid es ese.
//   {cmd:"release", busid:"2-1.4"} -> {ok}: corta la sesion y devuelve el
//                                    dispositivo a macOS
// Al cerrarse la conexion XPC el servicio libera todo lo que exporto esa
// conexion; al cerrarse el descriptor (fin de la sesion usbip) libera ese
// dispositivo.
#pragma once

#include <cstddef>

#define QVD_USBIPD_MACH_SERVICE "com.theqvd.client.usb"

// Cadena que solo llevan los binarios de un build de desarrollo del USB (requisito de firma solo por
// identificador). installer/macos-portable/sign-notarize.sh se niega a firmar una app que la contenga.
#define QVD_USB_DEV_BUILD_MARKER "QVD-USB-DEV-BUILD-NO-DISTRIBUIR"
// Igual para los builds que aceptan firmas Apple Development (QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT, solo pruebas).
#define QVD_USB_APPLE_DEVELOPMENT_MARKER "QVD-USB-APPLE-DEVELOPMENT-NO-DISTRIBUIR"

#define QVD_USBIPD_KEY_CMD "cmd"
#define QVD_USBIPD_KEY_BUSID "busid"
#define QVD_USBIPD_KEY_OK "ok"
#define QVD_USBIPD_KEY_ERROR "error"
#define QVD_USBIPD_KEY_DEVICES "devices"
#define QVD_USBIPD_KEY_FD "fd"
#define QVD_USBIPD_KEY_VID "vid"
#define QVD_USBIPD_KEY_PID "pid"
#define QVD_USBIPD_KEY_ALLOWED "allowed"
#define QVD_USBIPD_KEY_REASON "reason"

// Motivos de denegacion de la politica de dispositivos del servicio
#define QVD_USBIPD_REASON_HUB "hub"
#define QVD_USBIPD_REASON_HID_BOOT "hid-boot"
#define QVD_USBIPD_REASON_NETWORK "network"
#define QVD_USBIPD_REASON_INTERNAL "internal"
#define QVD_USBIPD_REASON_MOUNTED "mounted"

#define QVD_USBIPD_CMD_LIST "list"
#define QVD_USBIPD_CMD_EXPORT "export"
#define QVD_USBIPD_CMD_RELEASE "release"

// Formato estricto de busid de libusb en macOS: "<bus>-<puerto>[.<puerto>]*",
// bus 1..255, puertos 1..15 (cada puerto ocupa un nibble del locationID de
// IOKit, por eso como maximo 6 niveles), sin ceros a la izquierda.
inline bool qvd_usbipd_valid_busid(const char *s) {
    if (s == nullptr) {
        return false;
    }
    auto number = [&](const char *&p, unsigned max) -> bool {
        if (*p < '1' || *p > '9') {
            return false;
        }
        unsigned v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + unsigned(*p - '0');
            if (++digits > 3 || v > max) {
                return false;
            }
            ++p;
        }
        return true;
    };
    const char *p = s;
    if (!number(p, 255) || *p != '-') {
        return false;
    }
    ++p;
    for (int level = 0; level < 6; ++level) {
        if (!number(p, 15)) {
            return false;
        }
        if (*p == '\0') {
            return p - s < 32;
        }
        if (*p != '.') {
            return false;
        }
        ++p;
    }
    return false;
}
