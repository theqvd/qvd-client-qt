# USBIP QVD Flow: Perl Client vs Qt Client

This document describes the USBIP device sharing flow in QVD, comparing the legacy Perl client flow with the new Qt client flow. It highlights what is common (notably, the sysfs interface to the kernel) and what is different, with clear separation between the two implementations.

---


## Common Flow Elements

- **Sysfs Interface:**
   - Both clients interact with the Linux kernel's USBIP subsystem via sysfs files. The attach/export protocol is fundamentally the same: unbind, match, bind, export to socket.

---


## Perl Client Flow

**Main modules:**
- `Linux::USBIP` (Perl)
- QVD Perl client scripts

**Steps:**
1. **Device Preparation:**
   - Unbind device from its current driver (if any).
   - Add device to `match_busid` and bind to `usbip-host`.
2. **Protocol Handoff:**
   - Launches a setuid C wrapper to perform privileged sysfs operations.
   - Uses Perl's `Linux::USBIP` to write to sysfs and manage the socket fd.
3. **Export to VM:**
   - Duplicates the socket fd as required.
   - Writes the socket fd to `/sys/bus/usb/drivers/usbip-host/<busid>/usbip_sockfd`.
   - Initiates the USBIP protocol handoff.
4. **VM Attach:**
   - The VM side attaches using the standard USBIP attach sequence.

**Notes:**
- The Perl client is tightly coupled to the sysfs interface as it existed in 4.x/5.x kernels.
- Uses Perl modules and system calls for all sysfs and socket operations.

---


## Qt Client Flow

### Privilege Separation (Qt Client)

In QVD 5.1+, the Qt client implements strict privilege separation for all operations that require root privileges (such as writing to sysfs or loading kernel modules). This is achieved by delegating these actions to a minimal, purpose-built setuid-root helper program (`qvdusbiphelper`).

**Key points:**

- The main Qt client runs unprivileged.
- All privileged actions (writing to `/sys/bus/usb/...` or running `modprobe usbip-host`) are performed by invoking the `qvdusbiphelper` program, which is installed setuid root and only allows a very limited set of actions:
   - `--write-to-sys <path> <value>`: Only allows writing to files under `/sys/bus/usb/`.
   - `--modprobe usbip-host`: Only allows loading the `usbip-host` kernel module.
- The helper validates all arguments strictly and refuses any action outside its narrow scope.
- The helper is built from `qtclient/privileged/qvdusbiphelper.cpp` and installed as setuid root (see CMakeLists.txt for details).
- This approach minimizes the amount of trusted code running as root and reduces the attack surface.

**Example usage (from Qt client):**

```cpp
QProcess proc;
proc.start("qvdusbiphelper", QStringList() << "--write-to-sys" << sysfs_path << value);
proc.waitForFinished();
if (proc.exitCode() != 0) { /* handle error */ }
```

**Security notes:**
- The helper should be owned by root and have permissions 4755 (setuid root, world-executable or group-restricted as needed).
- All argument validation is performed in the helper; any invalid or unexpected input is rejected.
- The helper does not allow arbitrary command execution or sysfs access.


**Main files:**
- `shareusbdevice.cpp` (core sysfs and export logic)
- `qvdslaveclient.cpp` (slave command orchestration)
- `qvdclient.cpp` (main client logic)
- `mainwindow.cpp` (UI and user actions)
- `main.cpp` (application entry point)

**Steps:**
1. **User Action:**
   - User selects a USB device to share in the Qt GUI (`mainwindow.cpp`).
   - The GUI triggers the sharing logic in `qvdclient.cpp`.
2. **Slave Command Setup:**
   - `qvdclient.cpp` creates a `QVDSlaveClient` and issues a `ShareUSBDevice` command (`qvdslaveclient.cpp`).
3. **Device Preparation:**
   - `shareusbdevice.cpp` performs:
     - Unbind from current driver (if any).
     - Add to `match_busid` and bind to `usbip-host`.
     - All sysfs operations are done using C++ file I/O (std::ofstream, QFile, etc).
4. **Protocol Handoff:**
   - Duplicates the socket fd and clears `FD_CLOEXEC`.
   - Writes the socket fd to `/sys/bus/usb/drivers/usbip-host/<busid>/usbip_sockfd`.
   - Initiates the HTTP upgrade and USBIP protocol handoff over the NX tunnel.
5. **VM Attach:**
   - The VM side attaches using the standard USBIP attach sequence.

**Notes:**
- The Qt client mirrors the Perl flow but is implemented in C++/Qt idioms.
- Uses direct sysfs file access and Qt/C++ socket management.
- The flow is designed to be kernel-version aware, but may require updates for newer kernels (6.x+).

---

## Key Differences

| Step                | Perl Client Flow                | Qt Client Flow                  | Commonality                |
|---------------------|---------------------------------|----------------------------------|----------------------------|
| Language/Framework  | Perl + Linux::USBIP             | C++/Qt                          | None                       |
| Sysfs Operations    | Perl file I/O, system calls     | C++ file I/O, QFile, std::fstream| Yes (same sysfs interface) |
| Socket Management   | Perl + system calls             | Qt/C++ socket + fcntl           | Yes (fd handoff required)  |
| Protocol Handoff    | Perl HTTP/USBIP logic           | Qt HTTP/USBIP logic             | Yes (same protocol)        |
| User Interaction    | CLI or minimal UI               | Full Qt GUI                     | No                         |
| Kernel Sensitivity  | Tied to 4.x/5.x sysfs           | Needs adaptation for 6.x+        | Yes (sysfs/protocol)       |

---


## Detailed /sysfs Operations

This section summarizes the specific /sysfs files read and written by both the Perl and Qt clients during USB device sharing. Each operation is annotated with its context (unbind, bind, status check, etc.), referencing strace-inspired examples for clarity.

### Perl Client /sysfs Access

| Step/Context         | Operation | Path                                                      | Notes                                  |
|----------------------|-----------|-----------------------------------------------------------|----------------------------------------|
| Check device class   | read      | `/sys/bus/usb/devices/<busid>/bDeviceClass`               | Used to determine device type          |
| Check current driver | readlink  | `/sys/bus/usb/devices/<busid>/driver`                     | See if device is already bound         |
| Unbind from driver   | write     | `/sys/bus/usb/devices/<busid>/driver/unbind`              | Write busid to unbind                  |
| Bind to usbip-host   | write     | `/sys/bus/usb/drivers/usbip-host/match_busid`             | Write `add <busid>`                    |
| Bind to usbip-host   | write     | `/sys/bus/usb/drivers/usbip-host/bind`                    | Write busid to bind                    |
| Check usbip status   | read      | `/sys/bus/usb/devices/<busid>/usbip_status`               | (if present)                           |
| Export socket fd     | write     | `/sys/bus/usb/drivers/usbip-host/<busid>/usbip_sockfd`    | Pass socket fd for protocol handoff    |

#### Example (Perl, inspired by strace):
```
openat(AT_FDCWD, "/sys/bus/usb/devices/1-4/bDeviceClass", O_RDONLY|O_CLOEXEC)
readlink("/sys/devices/.../usb1/1-4/driver", ...)
openat(AT_FDCWD, "/sys/bus/usb/devices/1-4/driver/unbind", O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0666)
write(4, "1-4", 3)
openat(AT_FDCWD, "/sys/bus/usb/drivers/usbip-host/match_busid", O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0666)
write(4, "add 1-4", 7)
openat(AT_FDCWD, "/sys/bus/usb/drivers/usbip-host/bind", O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0666)
write(4, "1-4", 3)
openat(AT_FDCWD, "/sys/bus/usb/drivers/usbip-host/1-4/usbip_sockfd", O_WRONLY|O_CLOEXEC, 0666)
write(4, <socket-fd>, ...)
```

### Qt Client /sysfs Access

| Step/Context         | Operation | Path                                                      | Notes                                  |
|----------------------|-----------|-----------------------------------------------------------|----------------------------------------|
| Check usbip status   | read      | `/sys/bus/usb/devices/<busid>/usbip_status`               | Check if device is already exported    |
| Check current driver | access    | `/sys/bus/usb/devices/<busid>/driver`                     | See if device is already bound         |
| Unbind from driver   | write     | `/sys/bus/usb/devices/<busid>/driver/unbind`              | Write busid to unbind                  |
| Bind to usbip-host   | write     | `/sys/bus/usb/drivers/usbip-host/bind`                    | Write busid to bind                    |
| Export socket fd     | write     | `/sys/bus/usb/drivers/usbip-host/<busid>/usbip_sockfd`    | Pass socket fd for protocol handoff    |

#### Example (Qt, inspired by strace):
```
openat(AT_FDCWD, "/sys/bus/usb/devices/3-7/usbip_status", O_RDONLY)
read(31, "3\n", 8191)
access("/sys/bus/usb/devices/3-7/driver", F_OK)
openat(AT_FDCWD, "/sys/bus/usb/devices/3-7/driver/unbind", O_WRONLY|O_CREAT|O_TRUNC, 0666)
write(31, "3-7", 3)
openat(AT_FDCWD, "/sys/bus/usb/drivers/usbip-host/bind", O_WRONLY|O_CREAT|O_TRUNC, 0666)
write(31, "3-7", 3)
openat(AT_FDCWD, "/sys/bus/usb/drivers/usbip-host/3-7/usbip_sockfd", O_WRONLY|O_CLOEXEC, 0666)
write(31, <socket-fd>, ...)
```

### Notes
- The Perl client uses `match_busid` in addition to `bind`, while the Qt client (as shown) uses only `bind` (kernel version dependent).
- Both clients unbind the device from its current driver before binding to `usbip-host`.
- Both check device status and driver presence before acting.
- Both write the socket fd to `usbip_sockfd` for protocol handoff.

---


## Summary

- **Common:** Both flows use the same sysfs interface and USBIP protocol handoff.
- **Different:** Implementation language, user interface, and some details of file/socket handling.
- **Compatibility:** Both flows are sensitive to kernel version; sysfs/protocol changes in newer kernels may require updates to both implementations.

---

**For more details, see:**
- `shareusbdevice.cpp` (Qt sysfs and export logic)
- `Linux::USBIP` Perl module (Perl sysfs and export logic)
- QVD documentation and kernel changelogs for USBIP
