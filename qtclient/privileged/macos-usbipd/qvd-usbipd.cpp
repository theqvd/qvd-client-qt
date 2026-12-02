// qvd-usbipd: servicio del sistema (LaunchDaemon, root) que comparte por
// USB/IP dispositivos USB del Mac con el escritorio remoto QVD (#141).
//
// - Lo registra el cliente con SMAppService.daemon y lo aprueba el usuario
//   una vez (Ajustes > General > Items de inicio). launchd lo arranca bajo
//   demanda al primer mensaje en su MachService y sale solo tras un rato sin
//   clientes ni dispositivos exportados.
// - Control por XPC (protocolo en qvd_usbipd_protocol.h). Cada conexion
//   entrante tiene que cumplir el requisito de firma QVD_USBIPD_CLIENT_REQUIREMENT
//   (cliente QVD firmado por el equipo de Qindel); si no, no se atiende.
// - No abre ningun socket en escucha: por cada "export" crea un socketpair,
//   adopta un extremo como sesion usbip (usbipdcpp, Server::adopt_connection)
//   y devuelve el otro al cliente por XPC. Cada dispositivo exportado tiene su
//   propio LibusbServer con ese unico dispositivo, de modo que el descriptor
//   de un cliente solo puede importar el dispositivo que ese cliente exporto.
// - Nunca exporta nada por su cuenta (sin bind_existing_devices).
//
// Todo el estado (exportaciones, conexiones) vive en una cola serie (g_queue).
#include <dispatch/dispatch.h>
#include <xpc/xpc.h>

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <Security/Security.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include <fcntl.h>
#include <signal.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <libusb-1.0/libusb.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include "usbipdcpp/LibusbHandler/LibusbServer.h"
#include "usbipdcpp/LibusbHandler/tools.h"

#include "qvd_usbipd_config.h"
#include "qvd_usbipd_protocol.h"

namespace {

#if QVD_USBIPD_DEV_BUILD
// Para que sign-notarize.sh reconozca y rechace este binario
[[maybe_unused]] __attribute__((used)) const char kDevBuildMarker[] = QVD_USB_DEV_BUILD_MARKER;
#endif
#if QVD_USBIPD_APPLE_DEVELOPMENT
[[maybe_unused]] __attribute__((used)) const char kAppleDevelopmentMarker[] = QVD_USB_APPLE_DEVELOPMENT_MARKER;
#endif

constexpr const char *kLogDir = "/Library/Logs/QVD";
constexpr const char *kLogFile = "/Library/Logs/QVD/qvd-usbipd.log";
// Sin clientes ni exportaciones durante este tiempo, el servicio sale
// (launchd lo vuelve a arrancar con el siguiente mensaje).
constexpr int64_t kIdleExitSeconds = 60;

dispatch_queue_t g_queue;

std::atomic_bool g_event_stop{false};
std::thread g_event_thread;

// ---------------------------------------------------------------------------
// Exportaciones

struct Export;

// Fin de la sesion usbip (el cliente cerro el descriptor o el dispositivo
// desaparecio): se libera la exportacion. Llega en el hilo de la sesion, asi
// que solo encola el trabajo en g_queue (LibusbServer::stop espera a que la
// sesion termine: llamarlo aqui seria un interbloqueo).
void release_export_by_id(uint64_t id, const char *why);

class SessionEndObserver final : public usbipdcpp::ServerObserver {
public:
    uint64_t export_id = 0;

    void on_session_ended(std::uint64_t) override {
        const uint64_t id = export_id;
        dispatch_async(g_queue, ^{
            release_export_by_id(id, "fin de la sesion usbip");
        });
    }
};

struct Export {
    uint64_t id = 0;
    std::string busid;
    xpc_connection_t owner = nullptr; // no retenida: vive mientras este en g_peers
    pid_t owner_pid = 0;
    // Solo identidad (sin referencia propia: la tiene el servidor mientras la
    // exportacion viva). Al desconectar y reconectar, libusb crea otro objeto.
    libusb_device *dev = nullptr;
    uint16_t vid = 0;
    uint16_t pid = 0;
    // El observador tiene que sobrevivir al servidor: declarado antes, se
    // destruye despues.
    SessionEndObserver observer;
    std::unique_ptr<usbipdcpp::LibusbServer> server;
};

std::map<std::string, std::unique_ptr<Export>> g_exports; // por busid
std::set<xpc_connection_t> g_peers;
uint64_t g_next_export_id = 1;
uint64_t g_idle_generation = 0;

void schedule_idle_check();

// Para la sesion (si la hay), devuelve el dispositivo a su driver de macOS
// (LibusbServer::stop -> release_and_close_device -> attach_kernel_driver) y
// suelta las referencias de libusb.
void destroy_export(std::unique_ptr<Export> e, const char *why) {
    SPDLOG_INFO("liberando {} (pid {}): {}", e->busid, e->owner_pid, why);
    e->server->stop();
    e->server->get_server().remove_observer(&e->observer);
    e->server.reset();
    SPDLOG_INFO("{} devuelto a macOS", e->busid);
}

void release_export_by_id(uint64_t id, const char *why) {
    for (auto it = g_exports.begin(); it != g_exports.end(); ++it) {
        if (it->second->id == id) {
            auto e = std::move(it->second);
            g_exports.erase(it);
            destroy_export(std::move(e), why);
            schedule_idle_check();
            return;
        }
    }
}

void release_all_of(xpc_connection_t peer, const char *why) {
    std::vector<uint64_t> ids;
    for (auto &[busid, e]: g_exports) {
        if (peer == nullptr || e->owner == peer) {
            ids.push_back(e->id);
        }
    }
    for (auto id: ids) {
        release_export_by_id(id, why);
    }
}

// ---------------------------------------------------------------------------
// Inventario

// locationID de IOKit a partir de bus y puertos (lo inverso de lo que hace
// libusb en darwin: bus en el byte alto y un nibble por nivel de puerto).
uint32_t location_id(libusb_device *dev) {
    uint8_t ports[8];
    const int n = libusb_get_port_numbers(dev, ports, 8);
    uint32_t loc = uint32_t(libusb_get_bus_number(dev)) << 24;
    for (int i = 0; i < n && i < 6; ++i) {
        loc |= uint32_t(ports[i] & 0x0f) << (20 - 4 * i);
    }
    return loc;
}

std::string cfstring(CFTypeRef ref) {
    if (ref == nullptr || CFGetTypeID(ref) != CFStringGetTypeID()) {
        return {};
    }
    char buf[256];
    if (!CFStringGetCString((CFStringRef) ref, buf, sizeof(buf), kCFStringEncodingUTF8)) {
        return {};
    }
    std::string s(buf);
    const auto b = s.find_first_not_of(" \t");
    const auto e = s.find_last_not_of(" \t");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

// Lo que el servicio necesita de IOKit de cada dispositivo, sin abrirlo.
struct IoInfo {
    std::string vendor;
    std::string product;
    std::string serial;
    // USBPortType de IOUSBHostDevice (tIOUSBHostPortType): 1 captive (el
    // dispositivo no se puede desconectar de su puerto), 2 internal (no se
    // puede desconectar del Mac). -1 si no esta.
    int port_type = -1;
    // Puntos de montaje de los volumenes de este dispositivo (almacenamiento)
    std::vector<std::string> mounts;
};

// Volumenes montados: dispositivo BSD ("disk4s1") -> punto de montaje
std::map<std::string, std::string> mounted_bsd_devices() {
    std::map<std::string, std::string> out;
    struct statfs *mnt = nullptr;
    const int n = getmntinfo(&mnt, MNT_NOWAIT);
    for (int i = 0; i < n; ++i) {
        const std::string from = mnt[i].f_mntfromname;
        if (from.rfind("/dev/", 0) == 0) {
            out[from.substr(5)] = mnt[i].f_mntonname;
        }
    }
    return out;
}

// Volumenes montados que cuelgan (plano de servicios de IOKit) del
// dispositivo USB: IOMedia con "BSD Name", incluidos los volumenes APFS
// sintetizados, que estan por debajo del contenedor de la particion fisica.
std::vector<std::string> mounted_volumes_of(io_service_t dev, const std::map<std::string, std::string> &mounted) {
    std::vector<std::string> out;
    if (mounted.empty()) {
        return out;
    }
    io_iterator_t it = 0;
    if (IORegistryEntryCreateIterator(dev, kIOServicePlane, kIORegistryIterateRecursively, &it) != KERN_SUCCESS) {
        return out;
    }
    io_object_t child;
    while ((child = IOIteratorNext(it)) != 0) {
        if (IOObjectConformsTo(child, "IOMedia")) {
            CFTypeRef bsd = IORegistryEntryCreateCFProperty(child, CFSTR("BSD Name"), kCFAllocatorDefault, 0);
            if (auto m = mounted.find(cfstring(bsd)); m != mounted.end()) {
                out.push_back(m->second);
            }
            if (bsd != nullptr) {
                CFRelease(bsd);
            }
        }
        IOObjectRelease(child);
    }
    IOObjectRelease(it);
    return out;
}

// Datos de IOKit de todos los dispositivos USB, indexados por locationID.
std::map<uint32_t, IoInfo> iokit_info() {
    std::map<uint32_t, IoInfo> info;
    io_iterator_t it = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it) !=
        KERN_SUCCESS) {
        return info;
    }
    const auto mounted = mounted_bsd_devices();
    io_object_t svc;
    while ((svc = IOIteratorNext(it)) != 0) {
        CFTypeRef loc = IORegistryEntryCreateCFProperty(svc, CFSTR("locationID"), kCFAllocatorDefault, 0);
        CFTypeRef vendor = IORegistryEntryCreateCFProperty(svc, CFSTR("USB Vendor Name"), kCFAllocatorDefault, 0);
        CFTypeRef product = IORegistryEntryCreateCFProperty(svc, CFSTR("USB Product Name"), kCFAllocatorDefault, 0);
        CFTypeRef serial = IORegistryEntryCreateCFProperty(svc, CFSTR("USB Serial Number"), kCFAllocatorDefault, 0);
        CFTypeRef port = IORegistryEntryCreateCFProperty(svc, CFSTR("USBPortType"), kCFAllocatorDefault, 0);
        int32_t loc_value = 0;
        if (loc != nullptr && CFGetTypeID(loc) == CFNumberGetTypeID() &&
            CFNumberGetValue((CFNumberRef) loc, kCFNumberSInt32Type, &loc_value)) {
            IoInfo i{cfstring(vendor), cfstring(product), cfstring(serial)};
            int32_t port_value = -1;
            if (port != nullptr && CFGetTypeID(port) == CFNumberGetTypeID() &&
                CFNumberGetValue((CFNumberRef) port, kCFNumberSInt32Type, &port_value)) {
                i.port_type = port_value;
            }
            i.mounts = mounted_volumes_of(svc, mounted);
            info[uint32_t(loc_value)] = std::move(i);
        }
        for (CFTypeRef r: {loc, vendor, product, serial, port}) {
            if (r != nullptr) {
                CFRelease(r);
            }
        }
        IOObjectRelease(svc);
    }
    IOObjectRelease(it);
    return info;
}

// ---------------------------------------------------------------------------
// Politica de dispositivos
//
// El servicio, no solo la interfaz, decide que se puede exportar: cualquier
// proceso del usuario puede manejar al cliente QVD genuino (p. ej. contra un
// servidor falso), asi que la lista negra tiene que aplicarse aqui. Se
// deniegan por defecto: hubs (imposible), teclados y ratones HID boot,
// adaptadores de red, dispositivos internos o no extraibles y almacenamiento
// con volumenes montados. Excepcion: el administrador puede permitir VID:PID
// concretos (salvo hubs y volumenes montados) en kPolicyFile, que solo se
// tiene en cuenta si es de root:wheel y nadie mas puede escribir en el.
//
//   sudo defaults write /Library/Preferences/com.theqvd.client.usbipd AllowVidPid -array 046d:c52b

constexpr const char *kPolicyDir = "/Library/Preferences";
constexpr const char *kPolicyFile = "/Library/Preferences/com.theqvd.client.usbipd.plist";
constexpr off_t kPolicyMaxSize = 64 * 1024;

struct Policy {
    std::set<uint32_t> allow; // (vid << 16) | pid
};

// "vvvv:pppp" en hexadecimal, exactamente 4 + 4 cifras
bool parse_vidpid(const std::string &s, uint32_t &out) {
    if (s.size() != 9 || s[4] != ':') {
        return false;
    }
    uint32_t v = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i == 4) {
            continue;
        }
        const char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = uint32_t(c - '0');
        else if (c >= 'a' && c <= 'f') d = uint32_t(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = uint32_t(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    out = v;
    return true;
}

// Lee y valida un fichero de politica. state: lo que se encontro (para el
// registro); empieza por "fichero de politica ignorado" si no vale.
Policy read_policy(const char *path, const char *dir, std::string &state) {
    Policy p;
    struct stat dst{};
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    struct stat st{};
    if (fd < 0) {
        state = errno == ENOENT ? std::string("sin fichero de politica")
                                : std::string("fichero de politica ignorado: ") + std::strerror(errno);
    }
    else if (lstat(dir, &dst) != 0 || !S_ISDIR(dst.st_mode) || dst.st_uid != 0 || (dst.st_mode & 022) != 0) {
        state = std::string("fichero de politica ignorado: ") + dir + " no es de root o lo puede escribir otro";
    }
    else if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        state = "fichero de politica ignorado: no es un fichero normal";
    }
    else if (st.st_uid != 0 || st.st_gid != 0 || (st.st_mode & 022) != 0) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "uid %u, gid %u, permisos %03o", unsigned(st.st_uid), unsigned(st.st_gid),
                      unsigned(st.st_mode & 0777));
        state = std::string("fichero de politica ignorado: tiene que ser root:wheel y no escribible por grupo ni "
                            "otros (") + buf + ")";
    }
    else if (st.st_size > kPolicyMaxSize) {
        state = "fichero de politica ignorado: demasiado grande";
    }
    else {
        std::vector<UInt8> data(size_t(st.st_size));
        size_t got = 0;
        while (got < data.size()) {
            const ssize_t r = read(fd, data.data() + got, data.size() - got);
            if (r <= 0) {
                break;
            }
            got += size_t(r);
        }
        CFDataRef cfdata = CFDataCreate(kCFAllocatorDefault, data.data(), CFIndex(got));
        CFPropertyListRef plist = cfdata != nullptr ? CFPropertyListCreateWithData(kCFAllocatorDefault, cfdata,
                                                                                    kCFPropertyListImmutable,
                                                                                    nullptr, nullptr)
                                                    : nullptr;
        std::string bad;
        if (plist == nullptr || CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
            state = "fichero de politica ignorado: no es un plist con un diccionario";
        }
        else {
            CFTypeRef arr = CFDictionaryGetValue((CFDictionaryRef) plist, CFSTR("AllowVidPid"));
            if (arr != nullptr && CFGetTypeID(arr) == CFArrayGetTypeID()) {
                for (CFIndex i = 0; i < CFArrayGetCount((CFArrayRef) arr); ++i) {
                    const std::string item = cfstring(CFArrayGetValueAtIndex((CFArrayRef) arr, i));
                    uint32_t v;
                    if (parse_vidpid(item, v)) {
                        p.allow.insert(v);
                    }
                    else {
                        bad += bad.empty() ? "" : ", ";
                        bad += "'" + item + "'";
                    }
                }
            }
            char buf[64];
            std::snprintf(buf, sizeof(buf), "politica: %zu VID:PID permitidos", p.allow.size());
            state = buf;
            if (!bad.empty()) {
                state += " (ignorados por formato, se espera vvvv:pppp: " + bad + ")";
            }
        }
        if (plist != nullptr) CFRelease(plist);
        if (cfdata != nullptr) CFRelease(cfdata);
    }
    if (fd >= 0) {
        close(fd);
    }
    if (state.rfind("fichero de politica ignorado", 0) == 0) {
        p.allow.clear();
    }
    return p;
}

// Lee el fichero de politica en cada consulta (los cambios valen sin
// reiniciar el servicio). Solo registra cuando cambia lo que encuentra.
Policy load_policy() {
    static std::string last_state;
    std::string state;
    Policy p = read_policy(kPolicyFile, kPolicyDir, state);
    if (state != last_state) {
        if (state.rfind("fichero de politica ignorado", 0) == 0) {
            SPDLOG_WARN("{}: {}", kPolicyFile, state);
        }
        else {
            SPDLOG_INFO("{}: {}", kPolicyFile, state);
        }
        last_state = state;
    }
    return p;
}

enum class Deny { None, Hub, HidBoot, Network, Internal, Mounted };

// Codigo estable del protocolo (el cliente lo traduce para la interfaz)
const char *deny_code(Deny d) {
    switch (d) {
        case Deny::None: return "";
        case Deny::Hub: return QVD_USBIPD_REASON_HUB;
        case Deny::HidBoot: return QVD_USBIPD_REASON_HID_BOOT;
        case Deny::Network: return QVD_USBIPD_REASON_NETWORK;
        case Deny::Internal: return QVD_USBIPD_REASON_INTERNAL;
        case Deny::Mounted: return QVD_USBIPD_REASON_MOUNTED;
    }
    return "";
}

const char *deny_text(Deny d) {
    switch (d) {
        case Deny::None: return "";
        case Deny::Hub: return "los hubs no se pueden exportar";
        case Deny::HidBoot: return "teclado o raton (HID boot): denegado por la politica";
        case Deny::Network: return "adaptador de red: denegado por la politica";
        case Deny::Internal: return "dispositivo interno o no extraible: denegado por la politica";
        case Deny::Mounted: return "almacenamiento con volumenes montados: desmonta primero";
    }
    return "";
}

struct DeviceInfo {
    std::string busid;
    uint16_t vid = 0;
    uint16_t pid = 0;
    uint8_t device_class = 0;
    std::string interface_classes; // "03/01/01,03/00/00": clase/subclase/protocolo (configuracion activa)
    std::string manufacturer;
    std::string product;
    std::string serial;
    std::string description; // "fabricante producto"
    std::vector<std::string> mounts;
    Deny deny = Deny::None;        // por que no se puede exportar (None: se puede)
    Deny exempted = Deny::None;    // denegacion que la politica del administrador levanta
};

// Clasifica una interfaz (cualquier configuracion y altsetting)
void classify_interface(const libusb_interface_descriptor &alt, bool &hid_boot, bool &network, bool &cdc_rndis,
                        bool &cdc_data, bool &storage) {
    const uint8_t c = alt.bInterfaceClass, s = alt.bInterfaceSubClass, p = alt.bInterfaceProtocol;
    // HID (3), subclase boot (1), protocolo teclado (1) o raton (2)
    if (c == LIBUSB_CLASS_HID && s == 1 && (p == 1 || p == 2)) {
        hid_boot = true;
    }
    // Wireless Controller (e0: Bluetooth, RNDIS inalambrico), CDC Ethernet
    // (ECM 06), NCM (0d), MBIM (0e) y RNDIS de clase miscelanea (ef/04/01)
    if (c == 0xe0 || (c == 0x02 && (s == 0x06 || s == 0x0d || s == 0x0e)) || (c == 0xef && s == 0x04 && p == 0x01)) {
        network = true;
    }
    // RNDIS por CDC: comunicaciones 02/02 con protocolo de fabricante ff,
    // acompanada de una interfaz de datos CDC (0a). Un modem o puerto serie
    // CDC-ACM (02/02/01) con su 0a no es un adaptador de red.
    if (c == 0x02 && s == 0x02 && p == 0xff) {
        cdc_rndis = true;
    }
    if (c == 0x0a) {
        cdc_data = true;
    }
    if (c == LIBUSB_CLASS_MASS_STORAGE) {
        storage = true;
    }
}

DeviceInfo describe_device(libusb_device *dev, const std::map<uint32_t, IoInfo> &io, const Policy &policy) {
    DeviceInfo d;
    libusb_device_descriptor desc{};
    if (libusb_get_device_descriptor(dev, &desc) != 0) {
        d.deny = Deny::Hub; // sin descriptor no se exporta (no deberia pasar)
        return d;
    }
    d.busid = usbipdcpp::get_device_busid(dev);
    d.vid = desc.idVendor;
    d.pid = desc.idProduct;
    d.device_class = desc.bDeviceClass;
    bool hid_boot = false, network = desc.bDeviceClass == 0xe0, cdc_rndis = false, cdc_data = false;
    bool storage = desc.bDeviceClass == LIBUSB_CLASS_MASS_STORAGE;
    // Todas las configuraciones y altsettings: el escritorio remoto puede
    // cambiar de configuracion (SET_CONFIGURATION) una vez importado.
    for (uint8_t ci = 0; ci < desc.bNumConfigurations; ++ci) {
        libusb_config_descriptor *cfg = nullptr;
        if (libusb_get_config_descriptor(dev, ci, &cfg) != 0) {
            continue;
        }
        for (int k = 0; k < cfg->bNumInterfaces; ++k) {
            for (int a = 0; a < cfg->interface[k].num_altsetting; ++a) {
                classify_interface(cfg->interface[k].altsetting[a], hid_boot, network, cdc_rndis, cdc_data, storage);
            }
        }
        libusb_free_config_descriptor(cfg);
    }
    libusb_config_descriptor *active = nullptr;
    if (libusb_get_active_config_descriptor(dev, &active) == 0) {
        for (int k = 0; k < active->bNumInterfaces; ++k) {
            if (active->interface[k].num_altsetting < 1) {
                continue;
            }
            const auto &alt = active->interface[k].altsetting[0];
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%02x/%02x/%02x", alt.bInterfaceClass, alt.bInterfaceSubClass,
                          alt.bInterfaceProtocol);
            if (!d.interface_classes.empty()) {
                d.interface_classes += ",";
            }
            d.interface_classes += buf;
        }
        libusb_free_config_descriptor(active);
    }
    if (cdc_rndis && cdc_data) {
        network = true;
    }
    int port_type = -1;
    if (auto it = io.find(location_id(dev)); it != io.end()) {
        d.manufacturer = it->second.vendor;
        d.product = it->second.product;
        d.serial = it->second.serial;
        d.description = d.manufacturer;
        if (!d.product.empty()) {
            d.description = d.description.empty() ? d.product : d.description + " " + d.product;
        }
        port_type = it->second.port_type;
        if (storage) {
            d.mounts = it->second.mounts;
        }
    }
    // Primero lo que la politica no puede levantar
    if (desc.bDeviceClass == LIBUSB_CLASS_HUB) {
        d.deny = Deny::Hub;
        return d;
    }
    if (!d.mounts.empty()) {
        d.deny = Deny::Mounted;
        return d;
    }
    Deny deny = Deny::None;
    if (hid_boot) {
        deny = Deny::HidBoot;
    }
    else if (network) {
        deny = Deny::Network;
    }
    else if (port_type == 2) {
        // kIOUSBHostPortTypeInternal: dispositivos del propio Mac (teclado,
        // trackpad, iBridge en los Intel con T2). Los «captive» (1), soldados
        // a un dock o a un monitor, como su webcam, si se pueden compartir.
        deny = Deny::Internal;
    }
    if (deny != Deny::None && policy.allow.contains((uint32_t(d.vid) << 16) | d.pid)) {
        d.exempted = deny;
        deny = Deny::None;
    }
    d.deny = deny;
    return d;
}

std::vector<DeviceInfo> enumerate_devices() {
    std::vector<DeviceInfo> out;
    libusb_device **devs = nullptr;
    const ssize_t n = libusb_get_device_list(nullptr, &devs);
    if (n < 0) {
        SPDLOG_ERROR("libusb_get_device_list: {}", libusb_strerror(int(n)));
        return out;
    }
    const auto io = iokit_info();
    const auto policy = load_policy();
    for (ssize_t i = 0; i < n; ++i) {
        out.push_back(describe_device(devs[i], io, policy));
    }
    libusb_free_device_list(devs, 1);
    return out;
}

// ---------------------------------------------------------------------------
// Ordenes XPC

void reply_error(xpc_object_t reply, const std::string &msg) {
    xpc_dictionary_set_bool(reply, QVD_USBIPD_KEY_OK, false);
    xpc_dictionary_set_string(reply, QVD_USBIPD_KEY_ERROR, msg.c_str());
}

void cmd_list(xpc_object_t reply) {
    xpc_object_t arr = xpc_array_create(nullptr, 0);
    for (const auto &d: enumerate_devices()) {
        xpc_object_t o = xpc_dictionary_create(nullptr, nullptr, 0);
        xpc_dictionary_set_string(o, "busid", d.busid.c_str());
        xpc_dictionary_set_uint64(o, "vid", d.vid);
        xpc_dictionary_set_uint64(o, "pid", d.pid);
        xpc_dictionary_set_uint64(o, "class", d.device_class);
        xpc_dictionary_set_string(o, "interfaces", d.interface_classes.c_str());
        xpc_dictionary_set_string(o, "description", d.description.c_str());
        xpc_dictionary_set_string(o, "manufacturer", d.manufacturer.c_str());
        xpc_dictionary_set_string(o, "product", d.product.c_str());
        xpc_dictionary_set_string(o, "serial", d.serial.c_str());
        xpc_dictionary_set_bool(o, "exportable", d.deny != Deny::Hub);
        xpc_dictionary_set_bool(o, QVD_USBIPD_KEY_ALLOWED, d.deny == Deny::None);
        xpc_dictionary_set_string(o, QVD_USBIPD_KEY_REASON, deny_code(d.deny != Deny::None ? d.deny : d.exempted));
        xpc_dictionary_set_bool(o, "exported", g_exports.contains(d.busid));
        xpc_array_append_value(arr, o);
        xpc_release(o);
    }
    xpc_dictionary_set_value(reply, QVD_USBIPD_KEY_DEVICES, arr);
    xpc_release(arr);
    xpc_dictionary_set_bool(reply, QVD_USBIPD_KEY_OK, true);
}

// Aplica la politica al dispositivo que se va a exportar. Devuelve false (y
// rellena la respuesta) si no se puede.
bool export_allowed(libusb_device *dev, const std::string &busid, pid_t pid, xpc_object_t reply) {
    const auto d = describe_device(dev, iokit_info(), load_policy());
    if (d.deny != Deny::None) {
        reply_error(reply, deny_text(d.deny));
        xpc_dictionary_set_string(reply, QVD_USBIPD_KEY_REASON, deny_code(d.deny));
        std::string mounts;
        for (const auto &m: d.mounts) {
            mounts += (mounts.empty() ? " (" : ", ") + m;
        }
        SPDLOG_WARN("export {} {:04x}:{:04x} (pid {}) rechazado: {}{}{}", busid, d.vid, d.pid, pid, deny_text(d.deny),
                    mounts, mounts.empty() ? "" : ")");
        return false;
    }
    if (d.exempted != Deny::None) {
        SPDLOG_INFO("export {} {:04x}:{:04x} (pid {}): {} permitido por {}", busid, d.vid, d.pid, pid,
                    deny_code(d.exempted), kPolicyFile);
    }
    return true;
}

// expected: VID:PID que el cliente espera en ese busid ((vid << 16) | pid), si lo sabe
void cmd_export(xpc_connection_t peer, const std::string &busid, std::optional<uint32_t> expected,
                xpc_object_t reply) {
    libusb_device *dev = usbipdcpp::LibusbServer::find_by_busid(busid);
    if (dev == nullptr) {
        reply_error(reply, "dispositivo no encontrado");
        return;
    }
    libusb_device_descriptor desc{};
    if (libusb_get_device_descriptor(dev, &desc) != 0) {
        libusb_unref_device(dev);
        reply_error(reply, "no se pudo leer el descriptor del dispositivo");
        return;
    }
    // El busid es un puerto, no un dispositivo: si el cliente sabe que
    // dispositivo quiere (re-compartir al reconectar), tiene que ser ese.
    if (expected && *expected != ((uint32_t(desc.idVendor) << 16) | desc.idProduct)) {
        SPDLOG_WARN("export {} (pid {}) rechazado: hay {:04x}:{:04x} y se esperaba {:04x}:{:04x}", busid,
                    xpc_connection_get_pid(peer), desc.idVendor, desc.idProduct, *expected >> 16, *expected & 0xffff);
        libusb_unref_device(dev);
        reply_error(reply, "en ese puerto hay otro dispositivo");
        return;
    }
    if (auto it = g_exports.find(busid); it != g_exports.end()) {
        // macOS avisa al cliente de que se ha quitado el dispositivo antes de
        // que la sesion vieja falle (#141): si en el mismo puerto hay otro
        // objeto libusb con el mismo VID:PID, es el mismo dispositivo
        // reconectado y la exportacion vieja esta muerta: se libera. Si es
        // otro dispositivo, se espera a que la sesion vieja termine sola.
        const auto &old = *it->second;
        if (old.dev == dev || old.vid != desc.idVendor || old.pid != desc.idProduct) {
            libusb_unref_device(dev);
            reply_error(reply, "ya exportado");
            return;
        }
        release_export_by_id(old.id, "dispositivo desconectado y reconectado");
    }
    if (!export_allowed(dev, busid, xpc_connection_get_pid(peer), reply)) {
        libusb_unref_device(dev);
        return;
    }

    auto e = std::make_unique<Export>();
    e->id = g_next_export_id++;
    e->busid = busid;
    e->owner = peer;
    e->owner_pid = xpc_connection_get_pid(peer);
    e->dev = dev;
    e->vid = desc.idVendor;
    e->pid = desc.idProduct;
    e->observer.export_id = e->id;
    usbipdcpp::LibusbServerConfig cfg;
    cfg.skip_hub = true;
    e->server = std::make_unique<usbipdcpp::LibusbServer>(cfg);
    e->server->set_hotplug_enabled(false);

    // bind_host_device se queda con la referencia de dev pase lo que pase.
    // Es perezoso: el dispositivo se abre y se le quita a macOS (detach +
    // claim) cuando llega el OP_REQ_IMPORT por el descriptor.
    const auto r = e->server->bind_host_device(dev);
    if (r != usbipdcpp::DeviceOperationResult::Success) {
        e->server->stop();
        reply_error(reply, r == usbipdcpp::DeviceOperationResult::HubFiltered ? "los hubs no se pueden exportar"
                                                                               : "no se pudo preparar el dispositivo");
        SPDLOG_WARN("export {} (pid {}) rechazado: resultado {}", busid, e->owner_pid, int(r));
        return;
    }
    e->server->get_server().add_observer(&e->observer);

    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        SPDLOG_ERROR("socketpair: {}", std::strerror(errno));
        e->server->stop();
        reply_error(reply, "error interno");
        return;
    }
    for (int fd: sv) {
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    }
    // adopt_connection se queda con sv[0] (tambien si falla)
    const auto ec = e->server->get_server().adopt_connection(sv[0], "xpc pid " + std::to_string(e->owner_pid));
    if (ec) {
        SPDLOG_ERROR("adopt_connection: {}", ec.message());
        close(sv[1]);
        e->server->stop();
        reply_error(reply, "error interno");
        return;
    }
    xpc_object_t xfd = xpc_fd_create(sv[1]); // duplica el descriptor
    close(sv[1]);
    if (xfd == nullptr) {
        SPDLOG_ERROR("xpc_fd_create fallo");
        e->server->stop();
        reply_error(reply, "error interno");
        return;
    }
    xpc_dictionary_set_value(reply, QVD_USBIPD_KEY_FD, xfd);
    xpc_release(xfd);
    xpc_dictionary_set_bool(reply, QVD_USBIPD_KEY_OK, true);
    SPDLOG_INFO("exportado {} a pid {} (exportacion {})", busid, e->owner_pid, e->id);
    g_exports[busid] = std::move(e);
}

void cmd_release(xpc_connection_t peer, const std::string &busid, xpc_object_t reply) {
    auto it = g_exports.find(busid);
    if (it == g_exports.end()) {
        reply_error(reply, "no exportado");
        return;
    }
    if (it->second->owner != peer) {
        reply_error(reply, "exportado por otra conexion");
        return;
    }
    release_export_by_id(it->second->id, "release");
    xpc_dictionary_set_bool(reply, QVD_USBIPD_KEY_OK, true);
}

// Usuario con la sesion grafica activa (el de la pantalla). false si no hay
// (ventana de inicio de sesion) o no se puede saber.
bool console_uid(uid_t &uid) {
    gid_t gid = 0;
    CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid);
    if (name == nullptr) {
        return false;
    }
    const bool login_window = CFStringCompare(name, CFSTR("loginwindow"), 0) == kCFCompareEqualTo;
    CFRelease(name);
    return !login_window;
}

// Solo atiende al usuario que esta delante del Mac: otro usuario con sesion
// abierta en segundo plano (cambio rapido de usuario) o por ssh no puede
// quitarle los dispositivos USB.
bool peer_is_console_user(xpc_connection_t peer, const char *what) {
    const uid_t euid = xpc_connection_get_euid(peer);
    uid_t console = 0;
    if (!console_uid(console)) {
        SPDLOG_WARN("pid {} (euid {}) rechazado ({}): no hay usuario en la consola", xpc_connection_get_pid(peer),
                    euid, what);
        return false;
    }
    if (euid != console) {
        SPDLOG_WARN("pid {} (euid {}) rechazado ({}): no es el usuario de la consola (uid {})",
                    xpc_connection_get_pid(peer), euid, what, console);
        return false;
    }
    return true;
}

void handle_message(xpc_connection_t peer, xpc_object_t msg) {
    xpc_object_t reply = xpc_dictionary_create_reply(msg);
    if (reply == nullptr) {
        return; // no espera respuesta: no hacemos nada
    }
    const char *cmd = xpc_dictionary_get_string(msg, QVD_USBIPD_KEY_CMD);
    const char *busid = xpc_dictionary_get_string(msg, QVD_USBIPD_KEY_BUSID);
    if (cmd == nullptr) {
        reply_error(reply, "falta cmd");
    }
    else if (std::strcmp(cmd, QVD_USBIPD_CMD_LIST) == 0) {
        cmd_list(reply);
    }
    else if (std::strcmp(cmd, QVD_USBIPD_CMD_EXPORT) == 0 || std::strcmp(cmd, QVD_USBIPD_CMD_RELEASE) == 0) {
        if (!qvd_usbipd_valid_busid(busid)) {
            reply_error(reply, "busid no valido");
            SPDLOG_WARN("pid {}: busid no valido en {}", xpc_connection_get_pid(peer), cmd);
        }
        else if (cmd[0] == 'e') {
            // otra vez aqui: el usuario de la consola puede haber cambiado
            // desde que se abrio la conexion
            // vid y pid opcionales (uint64), los dos o ninguno
            xpc_object_t v = xpc_dictionary_get_value(msg, QVD_USBIPD_KEY_VID);
            xpc_object_t p = xpc_dictionary_get_value(msg, QVD_USBIPD_KEY_PID);
            std::optional<uint32_t> expected;
            bool ids_ok = (v == nullptr) == (p == nullptr);
            if (ids_ok && v != nullptr) {
                ids_ok = xpc_get_type(v) == XPC_TYPE_UINT64 && xpc_get_type(p) == XPC_TYPE_UINT64 &&
                         xpc_uint64_get_value(v) <= 0xffff && xpc_uint64_get_value(p) <= 0xffff;
                if (ids_ok) {
                    expected = uint32_t(xpc_uint64_get_value(v) << 16 | xpc_uint64_get_value(p));
                }
            }
            if (!ids_ok) {
                reply_error(reply, "vid/pid no validos");
            }
            else if (peer_is_console_user(peer, "export")) {
                cmd_export(peer, busid, expected, reply);
            }
            else {
                reply_error(reply, "solo el usuario de la consola puede exportar dispositivos");
            }
        }
        else {
            cmd_release(peer, busid, reply);
        }
    }
    else {
        reply_error(reply, "orden desconocida");
    }
    xpc_connection_send_message(peer, reply);
    xpc_release(reply);
}

// ---------------------------------------------------------------------------
// Ciclo de vida

[[noreturn]] void shutdown_and_exit(int code, const char *why) {
    SPDLOG_INFO("saliendo: {}", why);
    release_all_of(nullptr, why);
    g_event_stop = true;
    libusb_interrupt_event_handler(nullptr);
    if (g_event_thread.joinable()) {
        g_event_thread.join();
    }
    spdlog::shutdown();
    std::exit(code);
}

void schedule_idle_check() {
    const uint64_t gen = ++g_idle_generation;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, kIdleExitSeconds * int64_t(NSEC_PER_SEC)), g_queue, ^{
        if (gen == g_idle_generation && g_peers.empty() && g_exports.empty()) {
            shutdown_and_exit(0, "inactivo");
        }
    });
}

void accept_peer(xpc_connection_t peer) {
    const pid_t pid = xpc_connection_get_pid(peer);
    const uid_t euid = xpc_connection_get_euid(peer);
    xpc_connection_set_target_queue(peer, g_queue);
    if (!peer_is_console_user(peer, "conexion")) {
        xpc_connection_set_event_handler(peer, ^(xpc_object_t) {
        });
        xpc_connection_resume(peer);
        xpc_connection_cancel(peer);
        return;
    }
    xpc_connection_set_event_handler(peer, ^(xpc_object_t ev) {
        if (xpc_get_type(ev) == XPC_TYPE_ERROR) {
            if (ev == XPC_ERROR_PEER_CODE_SIGNING_REQUIREMENT) {
                SPDLOG_WARN("pid {} (euid {}) no cumple el requisito de firma: rechazado", pid, euid);
                xpc_connection_cancel(peer);
            }
            else if (ev == XPC_ERROR_CONNECTION_INVALID) {
                if (g_peers.erase(peer) != 0) {
                    release_all_of(peer, "conexion XPC cerrada");
                    SPDLOG_INFO("conexion de pid {} cerrada", pid);
                    xpc_release(peer);
                    schedule_idle_check();
                }
            }
            return;
        }
        if (xpc_get_type(ev) == XPC_TYPE_DICTIONARY) {
            handle_message(peer, ev);
        }
    });
    // El requisito se fija antes de activar la conexion: ningun mensaje de
    // un proceso que no lo cumpla llega al manejador.
    if (xpc_connection_set_peer_code_signing_requirement(peer, QVD_USBIPD_CLIENT_REQUIREMENT) != 0) {
        SPDLOG_ERROR("no se pudo fijar el requisito de firma para pid {}: conexion cerrada", pid);
        xpc_connection_resume(peer);
        xpc_connection_cancel(peer);
        return;
    }
    xpc_retain(peer);
    g_peers.insert(peer);
    ++g_idle_generation; // anula la salida por inactividad pendiente
    SPDLOG_INFO("conexion de pid {} (euid {})", pid, euid);
    xpc_connection_resume(peer);
}

void setup_logging(bool foreground) {
    std::vector<spdlog::sink_ptr> sinks;
    if (!foreground) {
        umask(022);
        mkdir(kLogDir, 0755);
        struct stat st{};
        // solo si el directorio es de root y nadie mas puede escribir en el
        // (/Library/Logs es escribible por el grupo admin)
        if (lstat(kLogDir, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == 0 && (st.st_mode & 022) == 0) {
            try {
                sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(kLogFile, 1024 * 1024, 3));
            } catch (const std::exception &) {
            }
        }
    }
    if (sinks.empty()) {
        sinks.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
    }
    auto logger = std::make_shared<spdlog::logger>("qvd-usbipd", sinks.begin(), sinks.end());
    logger->set_level(spdlog::level::info);
    logger->flush_on(spdlog::level::info);
    spdlog::set_default_logger(logger);
}

// TeamIdentifier de la firma de este proceso ("" si es ad-hoc o no tiene)
[[maybe_unused]] std::string own_team_id() {
    std::string team;
    SecCodeRef self = nullptr;
    if (SecCodeCopySelf(kSecCSDefaultFlags, &self) != errSecSuccess) {
        return team;
    }
    SecStaticCodeRef stat = nullptr;
    CFDictionaryRef info = nullptr;
    if (SecCodeCopyStaticCode(self, kSecCSDefaultFlags, &stat) == errSecSuccess &&
        SecCodeCopySigningInformation(stat, kSecCSSigningInformation, &info) == errSecSuccess && info != nullptr) {
        team = cfstring(CFDictionaryGetValue(info, kSecCodeInfoTeamIdentifier));
    }
    if (info != nullptr) CFRelease(info);
    if (stat != nullptr) CFRelease(stat);
    CFRelease(self);
    return team;
}

int list_to_stdout() {
    for (const auto &d: enumerate_devices()) {
        std::string extra;
        if (d.deny != Deny::None) {
            extra = std::string(" DENEGADO (") + deny_text(d.deny) + ")";
        }
        else if (d.exempted != Deny::None) {
            extra = std::string(" permitido por la politica (") + deny_code(d.exempted) + ")";
        }
        std::printf("%-12s %04x:%04x clase %02x [%s] %s%s\n", d.busid.c_str(), d.vid, d.pid, d.device_class,
                    d.interface_classes.c_str(), d.description.c_str(), extra.c_str());
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    // --list: diagnostico local (sin XPC, con los permisos de quien lo lance)
    // --check-policy <plist>: dice si un fichero de politica valdria y que permite
    const bool list_only = argc == 2 && std::strcmp(argv[1], "--list") == 0;
    if (argc == 3 && std::strcmp(argv[1], "--check-policy") == 0) {
        std::string path = argv[2];
        const auto slash = path.find_last_of('/');
        const std::string dir = slash == std::string::npos ? "." : slash == 0 ? "/" : path.substr(0, slash);
        std::string state;
        const Policy p = read_policy(path.c_str(), dir.c_str(), state);
        std::printf("%s\n", state.c_str());
        for (uint32_t v: p.allow) {
            std::printf("  permitido %04x:%04x\n", v >> 16, v & 0xffff);
        }
        return state.rfind("fichero de politica ignorado", 0) == 0 ? 1 : 0;
    }
    if (argc > 1 && !list_only) {
        std::fprintf(stderr, "uso: %s [--list | --check-policy <plist>]\n", argv[0]);
        return 64;
    }
    setup_logging(list_only);
#if QVD_USBIPD_DEV_BUILD
    // Un build de desarrollo acepta a cualquier proceso firmado (tambien
    // ad-hoc) con el identificador del cliente. Firmado con un equipo seria
    // un servicio root distribuible con esa puerta abierta: no arranca.
    if (const auto team = own_team_id(); !team.empty()) {
        SPDLOG_CRITICAL("BUILD DE DESARROLLO firmado con el equipo {}: no se arranca (los builds de desarrollo solo "
                        "se firman ad-hoc; para distribuir, compilar sin QVD_USBIPD_DEV_CLIENT_ID)", team);
        spdlog::shutdown();
        return 78; // EX_CONFIG
    }
#endif
    if (int r = libusb_init(nullptr); r != 0) {
        SPDLOG_ERROR("libusb_init: {}", libusb_strerror(r));
        return 1;
    }
    if (list_only) {
        return list_to_stdout();
    }
    if (geteuid() != 0) {
        SPDLOG_ERROR("qvd-usbipd tiene que ejecutarlo launchd como root");
        return 1;
    }
#if QVD_USBIPD_DEV_BUILD
    SPDLOG_WARN("BUILD DE DESARROLLO: requisito de firma de cliente = {}", QVD_USBIPD_CLIENT_REQUIREMENT);
#endif
    SPDLOG_INFO("qvd-usbipd arrancado (pid {})", getpid());

    signal(SIGPIPE, SIG_IGN);
    g_queue = dispatch_queue_create("com.theqvd.client.usbipd", DISPATCH_QUEUE_SERIAL);

    g_event_thread = std::thread([] {
        while (!g_event_stop) {
            const int r = libusb_handle_events(nullptr);
            if (r < 0 && r != LIBUSB_ERROR_INTERRUPTED) {
                SPDLOG_ERROR("libusb_handle_events: {}", libusb_strerror(r));
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });

    // launchd manda SIGTERM al dar de baja el servicio o al apagar: devolver
    // los dispositivos a macOS antes de salir
    signal(SIGTERM, SIG_IGN);
    dispatch_source_t term = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, g_queue);
    dispatch_source_set_event_handler(term, ^{
        shutdown_and_exit(0, "SIGTERM");
    });
    dispatch_resume(term);

    xpc_connection_t listener =
            xpc_connection_create_mach_service(QVD_USBIPD_MACH_SERVICE, g_queue, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    xpc_connection_set_event_handler(listener, ^(xpc_object_t ev) {
        if (xpc_get_type(ev) == XPC_TYPE_CONNECTION) {
            accept_peer((xpc_connection_t) ev);
        }
        else if (ev == XPC_ERROR_CONNECTION_INVALID) {
            SPDLOG_ERROR("MachService no disponible (¿arrancado fuera de launchd?)");
            shutdown_and_exit(1, "listener invalido");
        }
    });
    xpc_connection_resume(listener);
    dispatch_async(g_queue, ^{
        schedule_idle_check();
    });
    dispatch_main();
}
