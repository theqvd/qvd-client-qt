cmake_minimum_required(VERSION 3.16)

project(libqvdclient LANGUAGES CXX)



set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(USBIP_DATABASE "http://www.linux-usb.org/usb.ids")

find_package(QT NAMES Qt6 Qt5 COMPONENTS Core Network Test REQUIRED)
find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Core Network Test REQUIRED)
if (UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)

    # helpers/keyboarddetector.cpp needs X11/Intrinsic.h (libxt-dev) and
    # X11/extensions/XKBrules.h (libxkbfile-dev). Neither is covered by
    # FindX11's X11_INCLUDE_DIR/X11_LIBRARIES, so without this the build
    # fails with a missing-header error that gives no hint about which
    # package to install (#6040). Detected via pkg-config, same as the
    # rest of the X11 ecosystem provides .pc files for.
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(XT REQUIRED IMPORTED_TARGET xt)
    pkg_check_modules(XKBFILE REQUIRED IMPORTED_TARGET xkbfile)

    add_compile_definitions(USE_LIB_X11_KEYBOARD_DETECTION=1)
    message(STATUS "Using X11 based keyboard detection (Linux)")

    # libudev for USB hot-plug monitoring (issue #38)
    find_library(UDEV_LIBRARY udev REQUIRED)
    find_path(UDEV_INCLUDE_DIR libudev.h REQUIRED)
    message(STATUS "Using libudev for USB hotplug monitoring: ${UDEV_LIBRARY}")
endif()

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)


# Optionally build libqvdclient.a in addition to the .so, and link QVD_Client
# against it (issue #46, point 2). See doc/static-build.md for the current
# status of static Qt/OpenSSL linking.
option(BUILD_STATIC_QVDCLIENT "Also build libqvdclient as a static library (libqvdclient.a) and link QVD_Client against it" OFF)

set(QVDCLIENT_SOURCES
    backends/qvdbackend.cpp
    backends/qvdnxbackend.cpp
    backends/qvdxfreerdpbackend.cpp
    backends/xserverlauncher.cpp
    credentialprovider.cpp
    helpers/pathtools.cpp
    helpers/keyboarddetector.cpp
    helpers/linebuffer.cpp
    helpers/logmask.cpp
    helpers/portallocator.cpp
    helpers/qvdfilehelpers.cpp
    nxerrorcommanddata.cpp
    pulseaudio/pulseaudio.cpp
    qvdclient.cpp
    qvdconnectionparameters.cpp
    qvdhttp.cpp
    qvdhttpserver.cpp
    qvdnetworkreply.cpp
    slaveclient/commands/connectaudio.cpp
    slaveclient/commands/qvdslavecommand.cpp
    slaveclient/commands/shareusbdevice.cpp
    slaveclient/commands/slavesharefolderwithvm.cpp
    slaveclient/qvdslaveclient.cpp
    socketforwarder.cpp
    usbip/usbdevicelist.cpp
    usbip/usbdevice.cpp
    usbip/usbdatabase.cpp
    usbip/usbhotplugmonitor.cpp
    usbip/usbip.cpp
#    backends/qvdlibnxbackend.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/version.rc
)

# macOS (#141): cliente XPC del servicio USB qvd-usbipd y su registro con SMAppService. El servicio solo va en la app
# con QVD_ENABLE_USB_MACOS=1 (installer/macos-portable); sin el, el cliente no ofrece USB (lo mira en tiempo de
# ejecucion). Requisito de firma del servicio: equipo de Qindel + com.theqvd.client.usb.
# QVD_USBIPD_DEV_SERVICE_ID: SOLO DESARROLLO (firma ad-hoc), el servicio se comprueba solo por su identificador.
if (APPLE)
    enable_language(OBJCXX)
    set(QVD_USBIPD_TEAM_ID "MA65P2J3XT" CACHE STRING "Equipo de firma de Qindel (Developer ID)")
    set(QVD_USBIPD_DEV_SERVICE_ID "" CACHE STRING "SOLO DESARROLLO: identificador de firma del servicio USB, sin equipo")
    # Release: el servicio tiene que estar firmado con Developer ID del equipo. ON: SOLO PRUEBAS con un certificado
    # "Apple Development" del equipo (equipo + identificador; vale el de cualquier miembro). No distribuir.
    option(QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT "SOLO PRUEBAS: aceptar firmas Apple Development del equipo, no solo Developer ID" OFF)
    foreach (v QVD_USBIPD_TEAM_ID QVD_USBIPD_DEV_SERVICE_ID)
        if (NOT "${${v}}" MATCHES "^[A-Za-z0-9.-]*$")
            message(FATAL_ERROR "${v} no es un identificador valido: '${${v}}'")
        endif ()
    endforeach ()
    if (QVD_USBIPD_DEV_SERVICE_ID)
        set(QVD_USBIPD_CLIENT_DEV_BUILD 1)
        set(QVD_USBIPD_SERVICE_REQUIREMENT "identifier \"${QVD_USBIPD_DEV_SERVICE_ID}\"")
        message(WARNING "libqvdclient: BUILD DE DESARROLLO, el servicio USB se comprueba solo por su identificador "
                "'${QVD_USBIPD_DEV_SERVICE_ID}'. No distribuir.")
    else ()
        set(QVD_USBIPD_CLIENT_DEV_BUILD 0)
        # Developer ID: intermedio Developer ID (1.2.840.113635.100.6.2.6) y hoja Developer ID Application
        # (1.2.840.113635.100.6.1.13)
        set(devid "certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and ")
        if (QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT)
            set(devid "")
            message(WARNING "libqvdclient: QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=ON, se acepta un servicio USB firmado "
                    "con Apple Development de cualquier miembro del equipo ${QVD_USBIPD_TEAM_ID}. Solo para pruebas.")
        endif ()
        set(QVD_USBIPD_SERVICE_REQUIREMENT
            "anchor apple generic and ${devid}certificate leaf[subject.OU] = \"${QVD_USBIPD_TEAM_ID}\" and identifier \"com.theqvd.client.usb\"")
    endif ()
    if (QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT)
        set(QVD_USBIPD_CLIENT_APPLE_DEVELOPMENT 1)
    else ()
        set(QVD_USBIPD_CLIENT_APPLE_DEVELOPMENT 0)
    endif ()
    message(STATUS "libqvdclient: requisito del servicio USB: ${QVD_USBIPD_SERVICE_REQUIREMENT}")
    string(REPLACE "\\" "\\\\" QVD_USBIPD_SERVICE_REQUIREMENT_ESC "${QVD_USBIPD_SERVICE_REQUIREMENT}")
    string(REPLACE "\"" "\\\"" QVD_USBIPD_SERVICE_REQUIREMENT_ESC "${QVD_USBIPD_SERVICE_REQUIREMENT_ESC}")
    configure_file(usbip/macos/qvdusbipd_client_config.h.in "${CMAKE_CURRENT_BINARY_DIR}/qvdusbipd_client_config.h" @ONLY)
    list(APPEND QVDCLIENT_SOURCES usbip/macos/qvdusbipdclient.cpp usbip/macos/qvdusbservice.mm)
endif()

add_library(qvdclient SHARED ${QVDCLIENT_SOURCES})

set_property(TARGET qvdclient  PROPERTY CXX_STANDARD 17)
set_property(TARGET qvdclient  PROPERTY CXX_STANDARD_REQUIRED ON)

# Optional extension (see CredentialProvider): QVD_EXTENSION_DIR is a directory with a
# CMakeLists.txt that adds its sources to the qvdclient target (target_sources) and registers
# its provider with a CredentialProviderRegistrar. Empty by default = nothing extra is built.
# Not supported with BUILD_STATIC_QVDCLIENT (the linker would drop the unreferenced registrar).
set(QVD_EXTENSION_DIR "" CACHE PATH "Optional directory with an extension to build into libqvdclient")
if (QVD_EXTENSION_DIR)
    if (BUILD_STATIC_QVDCLIENT)
        message(FATAL_ERROR "QVD_EXTENSION_DIR cannot be combined with BUILD_STATIC_QVDCLIENT")
    endif()
    get_filename_component(QVD_EXTENSION_DIR_ABS "${QVD_EXTENSION_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    if (NOT EXISTS "${QVD_EXTENSION_DIR_ABS}/CMakeLists.txt")
        message(FATAL_ERROR "QVD_EXTENSION_DIR=${QVD_EXTENSION_DIR} has no CMakeLists.txt")
    endif()
    message(STATUS "Building QVD extension from ${QVD_EXTENSION_DIR_ABS}")
    add_subdirectory("${QVD_EXTENSION_DIR_ABS}" "${CMAKE_CURRENT_BINARY_DIR}/extension")
endif()


if (WIN32)
    set(EXTRA_LIBS wsock32 ws2_32 setupapi cfgmgr32 winmm)
endif()

if (UNIX AND NOT APPLE)
    set(EXTRA_LIBS PkgConfig::XT PkgConfig::XKBFILE)
endif()

if (APPLE)
    # Keyboard layout detection uses Text Input Sources (Carbon); no libX11 is linked on macOS.
    set(EXTRA_LIBS "-framework Carbon" "-framework CoreFoundation" "-framework CoreAudio" "-framework IOKit"
        "-framework Foundation" "-framework ServiceManagement" "-framework Security")
endif()

# We export this information so that other projects can use it
set(${PROJECT_NAME}_INCLUDE_DIRS ${PROJECT_SOURCE_DIR} CACHE INTERNAL "${PROJECT_NAME}: Include directories" FORCE)
set(${PROJECT_NAME}_LIB_DIRS ${PROJECT_BINARY_DIR} CACHE INTERNAL "${PROJECT_NAME}: Library directories" FORCE)

target_include_directories(qvdclient  PRIVATE ${X11_INCLUDE_DIR})
target_link_libraries(qvdclient  PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Network ${EXTRA_LIBS} ${X11_LIBRARIES})
if (UNIX AND NOT APPLE)
    target_include_directories(qvdclient PRIVATE ${UDEV_INCLUDE_DIR})
    target_link_libraries(qvdclient PRIVATE ${UDEV_LIBRARY})
endif()
target_compile_definitions(qvdclient  PRIVATE LIBQVDCLIENT_LIBRARY)
if (APPLE)
    target_include_directories(qvdclient PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../privileged/macos-usbipd")
endif()

if (BUILD_STATIC_QVDCLIENT)
    add_library(qvdclient_static STATIC ${QVDCLIENT_SOURCES})
    # Same file name as the shared lib: libqvdclient.a next to libqvdclient.so
    set_target_properties(qvdclient_static PROPERTIES OUTPUT_NAME qvdclient)
    set_property(TARGET qvdclient_static PROPERTY CXX_STANDARD 17)
    set_property(TARGET qvdclient_static PROPERTY CXX_STANDARD_REQUIRED ON)
    target_include_directories(qvdclient_static PRIVATE ${X11_INCLUDE_DIR})
    # PUBLIC: consumers of the static lib must link Qt/X11 themselves
    target_link_libraries(qvdclient_static PUBLIC Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Network ${EXTRA_LIBS} ${X11_LIBRARIES})
    # PUBLIC so that consumers get an empty LIBQVDCLIENT_EXPORT (no dllimport)
    target_compile_definitions(qvdclient_static PUBLIC QVDCLIENT_STATIC)
    install(TARGETS qvdclient_static ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

# Download database of USBIP ids
if (DOWNLOAD_USB_DATABASE)
    message(STATUS "Downloading USB database from ${USBIP_DATABASE}")
    file(DOWNLOAD ${USBIP_DATABASE} "${CMAKE_CURRENT_BINARY_DIR}/usb.ids")
else()
    message(STATUS "Not downloading USB database.")
endif()

##########################################################################
# Testing
##########################################################################
enable_testing(true)
add_executable(test_linebuffer        tests/tst_linebuffer.cpp)
add_executable(test_logmask           tests/tst_logmask.cpp)
add_executable(test_pulseaudio        tests/tst_pulseaudio.cpp)
add_executable(test_pathtools         tests/tst_pathtools.cpp)
add_executable(test_pathtools_portable tests/tst_pathtools_portable.cpp)
add_executable(test_usbip             tests/tst_usbip.cpp)
add_executable(test_keyboard_detector tests/tst_keyboard_detector.cpp)
add_executable(test_backend_params    tests/tst_backend_params.cpp)

target_link_libraries(test_linebuffer        PRIVATE Qt${QT_VERSION_MAJOR}::Test qvdclient)
target_link_libraries(test_logmask           PRIVATE Qt${QT_VERSION_MAJOR}::Test qvdclient)
target_link_libraries(test_pulseaudio        PRIVATE Qt${QT_VERSION_MAJOR}::Test Qt${QT_VERSION_MAJOR}::Network qvdclient)
target_link_libraries(test_pathtools         PRIVATE Qt${QT_VERSION_MAJOR}::Test qvdclient)
target_link_libraries(test_pathtools_portable PRIVATE Qt${QT_VERSION_MAJOR}::Core qvdclient)
target_link_libraries(test_usbip             PRIVATE Qt${QT_VERSION_MAJOR}::Test Qt${QT_VERSION_MAJOR}::Network qvdclient)
target_link_libraries(test_keyboard_detector PRIVATE Qt${QT_VERSION_MAJOR}::Test qvdclient)
target_link_libraries(test_backend_params    PRIVATE Qt${QT_VERSION_MAJOR}::Test Qt${QT_VERSION_MAJOR}::Network qvdclient)



if (WIN32)
    # Find the windeployqt executable
    get_target_property(QMAKE_EXECUTABLE Qt5::qmake IMPORTED_LOCATION)
    get_filename_component(QT_BINARY_DIR "${QMAKE_EXECUTABLE}" DIRECTORY)
    find_program(WINDEPLOYQT_EXECUTABLE NAMES windeployqt HINTS "${QT_BINARY_DIR}")
    message(STATUS "Found WinDeployQt: ${WINDEPLOYQT_EXECUTABLE}")

    # Add a custom command that is run POST_BUILD to deploy the Qt libraries
    add_custom_command(TARGET test_linebuffer POST_BUILD
        COMMAND "${WINDEPLOYQT_EXECUTABLE}"
        ARGS --verbose 1 -core -network --no-opengl-sw "$<TARGET_FILE_DIR:test_linebuffer>"
        COMMENT "Running windeployqt..."
    )

endif()





install(TARGETS qvdclient
       LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(TARGETS qvdclient
       PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDE_DIR}/qvdclient
       )

if(UNIX AND NOT APPLE)
    # qvd-client-qt#40: default.pa (base config for the client's own PulseAudio
    # instance) was never installed by the Linux packages, so
    # PathTools::getPulseaudioBaseConfig() could not find it on an installed
    # client. Install it to /usr/lib/qvd/etc/, one of the paths that function
    # searches; the debian packaging picks it up via the "usr/lib*" glob in
    # libqvdclient.install.
    install(FILES default.pa DESTINATION lib/qvd/etc)
endif()

set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "QVD Client library")
set(CPACK_PACKAGE_VENDOR "Qindel Group")
set(CPACK_PACKAGE_DESCRIPTION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../../README.md")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/../../LICENSE")
set(CPACK_PACKAGE_VERSION_MAJOR "${QVD_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${QVD_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${QVD_VERSION_REVISION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "QVD_Client")
set(CPACK_PACKAGE_EXECUTABLES "QVD_Client" "QVD_Client")

include(CPack)
include(InstallRequiredSystemLibraries)
