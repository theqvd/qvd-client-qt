// qvd-usbipd-probe: herramienta SOLO DE PRUEBA del servicio qvd-usbipd.
//   qvd-usbipd-probe list
//   qvd-usbipd-probe export <busid>   list + export + OP_REQ_IMPORT por el
//                                     descriptor recibido (comprueba status 0
//                                     y vid:pid) + release + list
//   qvd-usbipd-probe release <busid>
// Sale con 0 si todo fue bien.
#include <xpc/xpc.h>

#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "qvd_usbipd_config.h"
#include "qvd_usbipd_protocol.h"

namespace {

xpc_connection_t connect_service() {
    // PRIVILEGED: el servicio tiene que ser un LaunchDaemon del dominio del
    // sistema (no un agente de usuario que se haga pasar por el)
    xpc_connection_t c = xpc_connection_create_mach_service(QVD_USBIPD_MACH_SERVICE, nullptr,
                                                            XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    xpc_connection_set_event_handler(c, ^(xpc_object_t) {
    });
    if (xpc_connection_set_peer_code_signing_requirement(c, QVD_USBIPD_SERVICE_REQUIREMENT) != 0) {
        std::fprintf(stderr, "no se pudo fijar el requisito de firma del servicio\n");
    }
    xpc_connection_resume(c);
    return c;
}

// Devuelve la respuesta (hay que liberarla) o nullptr si no es un diccionario
xpc_object_t call(xpc_connection_t c, const char *cmd, const char *busid) {
    xpc_object_t msg = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_string(msg, QVD_USBIPD_KEY_CMD, cmd);
    if (busid != nullptr) {
        xpc_dictionary_set_string(msg, QVD_USBIPD_KEY_BUSID, busid);
    }
    xpc_object_t reply = xpc_connection_send_message_with_reply_sync(c, msg);
    xpc_release(msg);
    if (xpc_get_type(reply) != XPC_TYPE_DICTIONARY) {
        char *d = xpc_copy_description(reply);
        std::fprintf(stderr, "%s: sin respuesta valida: %s\n", cmd, d);
        free(d);
        xpc_release(reply);
        return nullptr;
    }
    if (!xpc_dictionary_get_bool(reply, QVD_USBIPD_KEY_OK)) {
        const char *e = xpc_dictionary_get_string(reply, QVD_USBIPD_KEY_ERROR);
        std::fprintf(stderr, "%s: error: %s\n", cmd, e ? e : "?");
        xpc_release(reply);
        return nullptr;
    }
    return reply;
}

// Imprime la lista; si busid no es nulo, devuelve su vid:pid en *vid/*pid
bool do_list(xpc_connection_t c, const char *busid, uint16_t *vid, uint16_t *pid) {
    xpc_object_t r = call(c, QVD_USBIPD_CMD_LIST, nullptr);
    if (r == nullptr) {
        return false;
    }
    bool found = busid == nullptr;
    xpc_object_t arr = xpc_dictionary_get_value(r, QVD_USBIPD_KEY_DEVICES);
    const size_t n = arr != nullptr && xpc_get_type(arr) == XPC_TYPE_ARRAY ? xpc_array_get_count(arr) : 0;
    for (size_t i = 0; i < n; ++i) {
        xpc_object_t d = xpc_array_get_value(arr, i);
        const char *b = xpc_dictionary_get_string(d, "busid");
        const auto v = uint16_t(xpc_dictionary_get_uint64(d, "vid"));
        const auto p = uint16_t(xpc_dictionary_get_uint64(d, "pid"));
        const char *w = xpc_dictionary_get_string(d, QVD_USBIPD_KEY_REASON);
        std::printf("  %-12s %04x:%04x clase %02x [%s] %s%s%s%s%s%s\n", b ? b : "?", v, p,
                    unsigned(xpc_dictionary_get_uint64(d, "class")), xpc_dictionary_get_string(d, "interfaces"),
                    xpc_dictionary_get_string(d, "description"),
                    xpc_dictionary_get_bool(d, "exportable") ? "" : " NO-EXPORTABLE",
                    xpc_dictionary_get_bool(d, QVD_USBIPD_KEY_ALLOWED) ? "" : " DENEGADO",
                    xpc_dictionary_get_bool(d, "exported") ? " EXPORTADO" : "", (w && *w) ? " - " : "",
                    w ? w : "");
        if (busid != nullptr && b != nullptr && std::strcmp(b, busid) == 0) {
            found = true;
            *vid = v;
            *pid = p;
        }
    }
    xpc_release(r);
    if (!found) {
        std::fprintf(stderr, "list: %s no esta en la lista\n", busid);
    }
    return found;
}

bool io_all(int fd, void *buf, size_t len, bool writing) {
    auto *p = static_cast<uint8_t *>(buf);
    while (len > 0) {
        pollfd pfd{fd, short(writing ? POLLOUT : POLLIN), 0};
        if (poll(&pfd, 1, 5000) != 1) {
            std::fprintf(stderr, "tiempo agotado en el descriptor\n");
            return false;
        }
        const ssize_t r = writing ? write(fd, p, len) : read(fd, p, len);
        if (r <= 0) {
            std::fprintf(stderr, "%s: %s\n", writing ? "write" : "read", r == 0 ? "EOF" : std::strerror(errno));
            return false;
        }
        p += r;
        len -= size_t(r);
    }
    return true;
}

// OP_REQ_IMPORT (usbip 1.1.1) y comprobacion de OP_REP_IMPORT
bool import_check(int fd, const char *busid, uint16_t vid, uint16_t pid) {
    uint8_t req[40] = {};
    const uint16_t version = htons(0x0111), code = htons(0x8003);
    std::memcpy(req, &version, 2);
    std::memcpy(req + 2, &code, 2);
    std::strncpy(reinterpret_cast<char *>(req + 8), busid, 31);
    if (!io_all(fd, req, sizeof(req), true)) {
        return false;
    }
    uint8_t hdr[8];
    if (!io_all(fd, hdr, sizeof(hdr), false)) {
        return false;
    }
    uint16_t rcode;
    uint32_t status;
    std::memcpy(&rcode, hdr + 2, 2);
    std::memcpy(&status, hdr + 4, 4);
    std::printf("OP_REP_IMPORT: code 0x%04x status %u\n", ntohs(rcode), ntohl(status));
    if (ntohs(rcode) != 0x0003 || ntohl(status) != 0) {
        return false;
    }
    // struct usbip_usb_device: path[256] busid[32] busnum devnum speed (u32)
    // idVendor idProduct (u16) ...
    uint8_t dev[312];
    if (!io_all(fd, dev, sizeof(dev), false)) {
        return false;
    }
    uint16_t rv, rp;
    std::memcpy(&rv, dev + 300, 2);
    std::memcpy(&rp, dev + 302, 2);
    rv = ntohs(rv);
    rp = ntohs(rp);
    char rbusid[33] = {};
    std::memcpy(rbusid, dev + 256, 32);
    std::printf("dispositivo importado: busid %s %04x:%04x (esperado %04x:%04x)\n", rbusid, rv, rp, vid, pid);
    return rv == vid && rp == pid && std::strcmp(rbusid, busid) == 0;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2 || ((std::strcmp(argv[1], "export") == 0 || std::strcmp(argv[1], "release") == 0) && argc != 3)) {
        std::fprintf(stderr, "uso: %s list | export <busid> | release <busid>\n", argv[0]);
        return 64;
    }
    xpc_connection_t c = connect_service();
    const char *busid = argc == 3 ? argv[2] : nullptr;
    int rc = 1;
    if (std::strcmp(argv[1], "list") == 0) {
        rc = do_list(c, nullptr, nullptr, nullptr) ? 0 : 1;
    }
    else if (std::strcmp(argv[1], "release") == 0) {
        xpc_object_t r = call(c, QVD_USBIPD_CMD_RELEASE, busid);
        if (r != nullptr) {
            std::printf("release %s: ok\n", busid);
            xpc_release(r);
            rc = 0;
        }
    }
    else if (std::strcmp(argv[1], "export") == 0) {
        uint16_t vid = 0, pid = 0;
        std::printf("list:\n");
        if (do_list(c, busid, &vid, &pid)) {
            xpc_object_t r = call(c, QVD_USBIPD_CMD_EXPORT, busid);
            const int fd = r != nullptr ? xpc_dictionary_dup_fd(r, QVD_USBIPD_KEY_FD) : -1;
            if (r != nullptr) {
                xpc_release(r);
            }
            if (fd >= 0) {
                std::printf("export %s: descriptor %d recibido\n", busid, fd);
                const bool ok = import_check(fd, busid, vid, pid);
                std::printf("import: %s\n", ok ? "OK" : "FALLO");
                xpc_object_t rr = call(c, QVD_USBIPD_CMD_RELEASE, busid);
                if (rr != nullptr) {
                    std::printf("release %s: ok\n", busid);
                    xpc_release(rr);
                }
                // tras el release el servicio ha cerrado su extremo
                uint8_t b;
                pollfd pfd{fd, POLLIN, 0};
                const bool closed = poll(&pfd, 1, 2000) == 1 && read(fd, &b, 1) <= 0;
                std::printf("descriptor cerrado por el servicio: %s\n", closed ? "si" : "no");
                close(fd);
                std::printf("list tras release:\n");
                do_list(c, nullptr, nullptr, nullptr);
                rc = ok && rr != nullptr && closed ? 0 : 1;
            }
        }
    }
    else {
        std::fprintf(stderr, "orden desconocida: %s\n", argv[1]);
        rc = 64;
    }
    xpc_connection_cancel(c);
    return rc;
}
