// qvdusbiphelper.cpp: Minimal privileged helper for QVD USBIP sysfs/modprobe actions
// Only allows specific, validated actions. Intended to be installed setuid root.
// It is invoked from the QVD USBIP implementation to perform privileged operations.
// Please see shareusbdevice.cpp for where it is invoked

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <regex>
#include <string>

// Regex for allowed sysfs write paths for USBIP
//
// Verified against the real sysfs tree (kernel 6.8, usbip-host module) that
// two paths ShareUSBDevice actually needs to write were missing here,
// silently breaking re-sharing a previously-exported device and returning
// the device to its original driver on disconnect (qvd-client-qt#75):
//   - usbip_release lives under drivers/usbip-host/<busid>/, not under
//     devices/<busid>/ (that fallback path is legacy and typically doesn't
//     exist on modern kernels).
//   - rebinding to the device's ORIGINAL driver on stop() needs to write to
//     drivers/<original-driver-name>/bind, not just drivers/usbip-host/bind.
//   - drivers/usbip-host/rebind is REQUIRED to remove a busid from the kernel
//     match_busid table: a plain "del" on an entry in state STUB_BUSID_ADDED is
//     a silent kernel no-op (drivers/usb/usbip/stub_main.c, del_match_busid()),
//     and a "del" while the device is still bound (STUB_BUSID_ALLOC) leaves the
//     entry in STUB_BUSID_REMOV, where stub_probe() rejects the busid forever
//     ("is not in match_busid table... skip!") and no add/del can recover it.
//     Writing the busid to drivers/usbip-host/rebind sets the entry to
//     STUB_BUSID_OTHER, reattaches the original driver (device_attach) and
//     clears the table slot. This is also what the official `usbip unbind`
//     tool does as its final step.
const char* ALLOWED_SYSFS_REGEX =
    R"(^/sys/bus/usb/devices/[^/]+/(driver/unbind|usbip_release)$)"
    R"(|^/sys/bus/usb/drivers/usbip-host/(match_busid|rebind)$)"
    R"(|^/sys/bus/usb/drivers/usbip-host/[^/]+/(usbip_sockfd|usbip_release)$)"
    R"(|^/sys/bus/usb/drivers/[^/]+/bind$)";

void usage() {
    std::cerr << "Usage: qvdusbiphelper --write-to-sys <path> <value>\n"
                 "       (Allowed path regex: "
              << ALLOWED_SYSFS_REGEX << ")\n"
                                        "       qvdusbiphelper --modprobe\n"
                                        "         (Always runs: modprobe usbip-host, no extra arguments allowed)\n"
                                        "\n"
                                        "Exit status codes:\n"
                                        "  0  Success\n"
                                        "  1  Usage error\n"
                                        "  2  Path not allowed by regex\n"
                                        "  3  Failed to open sysfs file (permission or not found)\n"
                                        "  4  Failed to write to sysfs file\n"
                                        "  5  Failed to exec modprobe\n"
                                        "  6  Not running as effective root (euid != 0)\n";
    exit(1);
}

// Check if running with effective root permissions
int check_euid() {
    if (geteuid() != 0) {
        std::cerr << "qvdusbiphelper must run with effective UID 0 (root). Current euid: " << geteuid() << std::endl;
        return 6;
    }
    return 0;
}

int main(int argc, char* argv[]) {
    int check = check_euid();
    if (check != 0) return check;

    if (argc < 2) usage();

    if (strcmp(argv[1], "--write-to-sys") == 0) {
        if (argc != 4) usage();
        std::string path = argv[2];
        static const std::regex allowed_regex(ALLOWED_SYSFS_REGEX);
        if (!std::regex_match(path, allowed_regex)) {
            std::cerr << "Invalid or not allowed sysfs path: " << path << std::endl;
            return 2;
        }
        int fd = open(path.c_str(), O_WRONLY);
        if (fd < 0) {
            std::cerr << "Failed to open: " << path << ", errno: " << errno << std::endl;
            return 3;
        }
        ssize_t written = write(fd, argv[3], strlen(argv[3]));
        if (written < 0) {
            std::cerr << "Failed to write to: " << path << ", errno: " << errno << std::endl;
            close(fd);
            return 4;
        }
        close(fd);
        return 0;
    } else if (strcmp(argv[1], "--modprobe") == 0) {
        if (argc != 2) usage();
        // Always run modprobe usbip-host, no extra arguments allowed.
        //
        // This binary is setuid root, so the caller's environment must never
        // reach modprobe: execl() (unlike execv()) inherits environ as-is,
        // and modprobe/kmod honors MODPROBE_OPTIONS (e.g. "--config <file>"
        // with a hostile "install" directive, or "-d <dir>" pointing at a
        // fake module tree) -- letting any local unprivileged user who runs
        // this setuid binary directly escalate to root. Use execle() with a
        // minimal, fixed environment instead.
        char *const safe_env[] = {(char *)"PATH=/sbin:/usr/sbin:/bin:/usr/bin", nullptr};
        execle("/sbin/modprobe", "modprobe", "usbip-host", (char *)nullptr, safe_env);
        // If execle fails
        std::cerr << "Failed to exec modprobe, errno: " << errno << std::endl;
        return 5;
    } else {
        usage();
    }
}
