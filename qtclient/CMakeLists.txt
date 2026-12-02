
cmake_minimum_required(VERSION 3.16)
project(QVD_Client)

# Use FHS-compliant install directories (lib vs lib64)
include(GNUInstallDirs)

# You can tweak some common (for all subprojects) stuff here. For example:
set(CMAKE_DISABLE_IN_SOURCE_BUILD ON)
set(CMAKE_DISABLE_SOURCE_CHANGES  ON)

set_property(GLOBAL PROPERTY CMAKE_CXX_STANDARD 17)
set_property(GLOBAL PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)


if ("${CMAKE_SOURCE_DIR}" STREQUAL "${CMAKE_BINARY_DIR}")
  message(SEND_ERROR "In-source builds are not allowed.")
endif ()

set(CMAKE_VERBOSE_MAKEFILE OFF)
set(CMAKE_COLOR_MAKEFILE   ON)

# Remove 'lib' prefix for shared libraries on Windows
if (WIN32)
  set(CMAKE_SHARED_LIBRARY_PREFIX "")
endif ()

if (MSVC)
  # Force MSVC to treat source files AND narrow string/char literals as UTF-8,
  # regardless of the active system codepage. Without this, MSVC guesses the
  # source encoding from the codepage when there's no BOM, which mangles
  # multi-byte UTF-8 literals (e.g. u8"..." with non-ASCII chars) into mojibake.
  add_compile_options(/utf-8)
endif ()


if (SANITIZE)
    set(SANITIZE_FLAGS "-fsanitize=address -fsanitize=undefined")

    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${SANITIZE_FLAGS}")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${SANITIZE_FLAGS}")
endif()

if(DEFINED ENV{QVD_VERSION_MAJOR})
    set(QVD_VERSION_MAJOR "$ENV{QVD_VERSION_MAJOR}")
endif()

if(DEFINED ENV{QVD_VERSION_MINOR})
    set(QVD_VERSION_MINOR "$ENV{QVD_VERSION_MINOR}")
endif()

if(DEFINED ENV{QVD_VERSION_REVISION})
    set(QVD_VERSION_REVISION "$ENV{QVD_VERSION_REVISION}")
endif()

if(DEFINED ENV{QVD_BUILD})
    set(QVD_BUILD "$ENV{QVD_BUILD}")
endif()

if(DEFINED ENV{QVD_VERSION_FULL})
    set(QVD_VERSION_FULL "$ENV{QVD_VERSION_FULL}")
endif()

if(DEFINED ENV{QVD_PRERELEASE})
    set(QVD_PRERELEASE 1)
endif()


if(DEFINED ENV{GIT_COMMIT})
    set(GIT_COMMIT "$ENV{GIT_COMMIT}")
endif()


if (NOT QVD_VERSION_MAJOR)
    set (QVD_VERSION_MAJOR 5)
endif()

if (NOT QVD_VERSION_MINOR)
    set (QVD_VERSION_MINOR 1)
endif()

# NOT DEFINED: una revisión 0 explícita (etiqueta x.y.0) no debe pasar a 3.
if (NOT DEFINED QVD_VERSION_REVISION OR QVD_VERSION_REVISION STREQUAL "")
    set (QVD_VERSION_REVISION 3)
endif()

if (NOT QVD_BUILD)
    set (QVD_BUILD 0)
endif()

# Optional suffix for the version of builds that add an extension (e.g. "+name").
set(QVD_VERSION_SUFFIX "" CACHE STRING "Optional suffix appended to the version")

set(QVD_VERSION_FULL "${QVD_VERSION_MAJOR}.${QVD_VERSION_MINOR}.${QVD_VERSION_REVISION}${QVD_VERSION_SUFFIX}")

set (QVD_VERSION "${QVD_VERSION_MAJOR}.${QVD_VERSION_MINOR}.${QVD_VERSION_REVISION}")

if (NOT QVD_VERSION_FULL)
    # QVD_VERSION_FULL is what we get from 'git describe', containing any additional
    # suffixes to the version, eg '4.2.0-rc1'.
    #
    # This can only be used in places where such version strings are acceptable.
    set(QVD_VERSION_FULL "${QVD_VERSION}")
endif()

execute_process(
    COMMAND git rev-parse --short HEAD
    RESULT_VARIABLE GIT_COMMIT_RESULT
    OUTPUT_VARIABLE GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    )

message(STATUS "Building QVD with version ${QVD_VERSION_FULL} (${QVD_VERSION})")
if (QVD_PRERELEASE)
    message(STATUS "Building a pre-release version")
    add_compile_definitions(QVD_PRERELEASE=1)
endif()
message(STATUS "Build ${QVD_BUILD}")
message(STATUS "Git commit ${GIT_COMMIT}")

add_compile_definitions(QVD_VERSION=${QVD_VERSION})
add_compile_definitions(QVD_VERSION_MAJOR=${QVD_VERSION_MAJOR})
add_compile_definitions(QVD_VERSION_MINOR=${QVD_VERSION_MINOR})
add_compile_definitions(QVD_VERSION_REVISION=${QVD_VERSION_REVISION})
add_compile_definitions(QVD_VERSION_FULL="${QVD_VERSION_FULL}")
add_compile_definitions(QVD_BUILD=${QVD_BUILD})
add_compile_definitions(GIT_COMMIT="${GIT_COMMIT}")

# NOTE: The order matters! The most independent ones should go first.
add_subdirectory(libqvdclient) # B is a static library (depends on Boost)
add_subdirectory(gui) # C is a shared library (depends on B and external XXX)

# ENABLE_USBIP=OFF is for installs that must never require admin rights (no
# UAC/sudo prompt at all, ever -- see #119/#120/#121/#122). It skips building
# the two privileged helper binaries (qvdusbhelper.exe / qvdusbiphelper) *and*
# tells libqvdclient (via the QVD_ENABLE_USBIP compile definition below) to
# refuse the elevated shell-out fallback in UsbIp::runElevated() instead of
# silently still prompting for elevation when a system-wide usbipd/service
# happens to be present. The USB device list UI and .ini/CLI/env parsing of
# shared_usb_devices still compile and work either way; sharing a device with
# this off just fails cleanly instead of ever showing a UAC prompt.
option(ENABLE_USBIP "Build the privileged USBIP helper and allow elevated bind/unbind. Disable for installs that must never require admin rights" ON)
target_compile_definitions(qvdclient PRIVATE "QVD_ENABLE_USBIP=$<BOOL:${ENABLE_USBIP}>")
if (TARGET qvdclient_static)
    target_compile_definitions(qvdclient_static PRIVATE "QVD_ENABLE_USBIP=$<BOOL:${ENABLE_USBIP}>")
endif()
# QVD_Client (the gui executable, mainwindow.cpp etc.) also needs to see this
# definition: it builds the "Compartir dispositivo USB" tab/panel directly,
# not through libqvdclient, so it must be able to gate that UI on the same
# flag (#122 follow-up: the tab was still visible/clickable with no helper
# behind it when ENABLE_USBIP=OFF).
target_compile_definitions(QVD_Client PRIVATE "QVD_ENABLE_USBIP=$<BOOL:${ENABLE_USBIP}>")

if (ENABLE_USBIP)
if (WIN32)
    # Windows: a native Win32 service that performs usbipd bind/unbind on behalf
    # of the non-elevated client over an ACL-restricted named pipe, so no UAC
    # prompt is shown. See privileged/win/qvdusbhelper_service.cpp for the design.
    add_executable(qvdusbhelper privileged/win/qvdusbhelper_service.cpp)
    target_link_libraries(qvdusbhelper advapi32)
    # Static CRT: this binary ships alone (installer/msi/QvdUsbHelper.wxs,
    # #119) with no bundled VC++ Redistributable. Dynamic linking (CMake's
    # MSVC default) made it depend on vcruntime140.dll/msvcp140.dll, absent
    # on a clean Windows machine -- the service timed out on start (Win32
    # DLL load failure surfaces as SCM start timeout, not a clean error).
    # Confirmed with a real blind install on a pristine Windows 11 test VM (
    # 'basecamp' snapshot, no Visual Studio/redist ever installed).
    set_target_properties(qvdusbhelper PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    install(TARGETS qvdusbhelper DESTINATION bin)
else()
    # Linux/Unix: setuid-root helper for USBIP sysfs/modprobe actions.
    add_executable(qvdusbiphelper privileged/qvdusbiphelper.cpp)
    install(TARGETS qvdusbiphelper DESTINATION bin)

    # NOTE: After install, usbiphelper should be setuid root:
    # sudo chown root:root <install-prefix>/bin/usbiphelper
    # sudo chmod 4755 <install-prefix>/bin/usbiphelper

    if(NOT APPLE)
        # udev rule granting the active-seat user access to USB device nodes, needed
        # by FreeRDP's urbdrc channel (xfreerdp /usb) for USB redirection (issue #47).
        # Installs to <prefix>/lib/udev/rules.d (= /usr/lib/udev/rules.d), read by
        # udev on both merged- and split-usr distributions. Linux-only: udev doesn't
        # exist on macOS.
        install(FILES udev/60-qvd-client-usb.rules DESTINATION lib/udev/rules.d)
    endif()
endif()
endif() # ENABLE_USBIP

# Write the version 
# Write the version plus optional build metadata file. Keep plain semantic version (with optional suffix) so external tooling can append build metadata (git/timestamp) without
# breaking RPM NEVRA ordering. Git commit and timestamp are handled in packaging scripts to form the Release field.
file(WRITE "${CMAKE_BINARY_DIR}/qvd_version.txt" "${QVD_VERSION_FULL}")
