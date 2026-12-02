# Servicio qvd-usbipd para macOS (redireccion USB, #141) y su sonda de prueba.
# Proyecto aparte del cliente: usbipdcpp necesita C++23 y el cliente compila
# en C++17. Lo construye installer/macos-portable/build-usbipd.sh.
#
#   cmake -S qtclient/privileged/macos-usbipd -B <build> \
#         -DUSBIPDCPP_SOURCE_DIR=<clon de usbipdcpp, rama qvd-adopt-fd>
#
# Opciones:
#   QVD_USBIPD_APP_BUNDLE_ID   bundle id de la app que contiene el servicio
#                              (AssociatedBundleIdentifiers del plist)
#   QVD_USBIPD_CLIENT_ID       identificador de firma del cliente que puede
#                              conectarse (release: con el equipo de Qindel)
#   QVD_USBIPD_DEV_CLIENT_ID   SOLO DESARROLLO: el servicio acepta al cliente
#                              solo por su identificador de firma, sin equipo
#                              (binarios con firma ad-hoc). Vacio = release.
#                              Cualquier proceso local puede firmarse ad-hoc
#                              con ese identificador: no distribuir nunca.
#   QVD_USBIPD_DEV_SERVICE_ID  idem para el servicio (lo comprueba la sonda)
#   QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT  OFF (release): cliente y servicio tienen
#                              que estar firmados con Developer ID del equipo.
#                              ON: SOLO PRUEBAS con un certificado "Apple
#                              Development" del equipo (equipo + identificador;
#                              vale el de cualquier miembro). No distribuir.
#   QVD_USBIPD_CLIENT_MIN_VERSION  version minima (CFBundleShortVersionString)
#                              del cliente que puede conectarse
cmake_minimum_required(VERSION 3.22)
project(qvd_usbipd CXX)

if (NOT APPLE)
    message(FATAL_ERROR "qvd-usbipd es solo para macOS")
endif ()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(USBIPDCPP_SOURCE_DIR "" CACHE PATH "Clon de usbipdcpp con Server::adopt_connection (rama qvd-adopt-fd)")
set(QVD_USBIPD_TEAM_ID "MA65P2J3XT" CACHE STRING "Equipo de firma de Qindel (Developer ID)")
set(QVD_USBIPD_APP_BUNDLE_ID "com.theqvd.client" CACHE STRING "Bundle id de la app que contiene el servicio")
set(QVD_USBIPD_CLIENT_ID "com.theqvd.client" CACHE STRING "Identificador de firma del cliente autorizado")
set(QVD_USBIPD_SERVICE_ID "com.theqvd.client.usb" CACHE STRING "Identificador de firma del servicio")
set(QVD_USBIPD_DEV_CLIENT_ID "" CACHE STRING "SOLO DESARROLLO: identificador de firma del cliente, sin equipo")
set(QVD_USBIPD_DEV_SERVICE_ID "" CACHE STRING "SOLO DESARROLLO: identificador de firma del servicio, sin equipo")
option(QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT "SOLO PRUEBAS: aceptar firmas Apple Development del equipo, no solo Developer ID" OFF)
set(QVD_USBIPD_CLIENT_MIN_VERSION "5.2.0" CACHE STRING "Version minima del cliente (CFBundleShortVersionString)")
if (NOT QVD_USBIPD_CLIENT_MIN_VERSION MATCHES "^[0-9]+(\\.[0-9]+)*$")
    message(FATAL_ERROR "QVD_USBIPD_CLIENT_MIN_VERSION no es una version valida: '${QVD_USBIPD_CLIENT_MIN_VERSION}'")
endif ()
foreach (v QVD_USBIPD_TEAM_ID QVD_USBIPD_APP_BUNDLE_ID QVD_USBIPD_CLIENT_ID QVD_USBIPD_SERVICE_ID
         QVD_USBIPD_DEV_CLIENT_ID QVD_USBIPD_DEV_SERVICE_ID)
    if (NOT "${${v}}" MATCHES "^[A-Za-z0-9.-]*$")
        message(FATAL_ERROR "${v} no es un identificador valido: '${${v}}'")
    endif ()
endforeach ()

if (NOT USBIPDCPP_SOURCE_DIR OR NOT EXISTS "${USBIPDCPP_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "USBIPDCPP_SOURCE_DIR tiene que apuntar a un clon de usbipdcpp (rama qvd-adopt-fd)")
endif ()
if (NOT EXISTS "${USBIPDCPP_SOURCE_DIR}/tests/test_adopt_connection.cpp")
    message(FATAL_ERROR "${USBIPDCPP_SOURCE_DIR} no tiene Server::adopt_connection (rama qvd-adopt-fd)")
endif ()

# Developer ID: certificado intermedio Developer ID (1.2.840.113635.100.6.2.6) y hoja Developer ID Application
# (1.2.840.113635.100.6.1.13), como el requisito designado que pone codesign. Un "Apple Development" de cualquier
# miembro del equipo no basta. Al cliente se le exige ademas una version minima (comparacion numerica por
# componentes: 5.10.0 >= 5.2.0).
set(QVD_USBIPD_DEVID "certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and ")
if (QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT)
    set(QVD_USBIPD_DEVID "")
    set(QVD_USBIPD_APPLE_DEVELOPMENT 1)
    message(WARNING "qvd-usbipd: QVD_USBIPD_ALLOW_APPLE_DEVELOPMENT=ON, se aceptan firmas Apple Development de "
            "cualquier miembro del equipo ${QVD_USBIPD_TEAM_ID}. Solo para pruebas: no distribuir.")
else ()
    set(QVD_USBIPD_APPLE_DEVELOPMENT 0)
endif ()
set(QVD_USBIPD_RELEASE_CLIENT_REQ
    "anchor apple generic and ${QVD_USBIPD_DEVID}certificate leaf[subject.OU] = \"${QVD_USBIPD_TEAM_ID}\" and identifier \"${QVD_USBIPD_CLIENT_ID}\" and info[CFBundleShortVersionString] >= \"${QVD_USBIPD_CLIENT_MIN_VERSION}\"")
set(QVD_USBIPD_RELEASE_SERVICE_REQ
    "anchor apple generic and ${QVD_USBIPD_DEVID}certificate leaf[subject.OU] = \"${QVD_USBIPD_TEAM_ID}\" and identifier \"${QVD_USBIPD_SERVICE_ID}\"")
if (QVD_USBIPD_DEV_CLIENT_ID)
    set(QVD_USBIPD_DEV_BUILD 1)
    set(QVD_USBIPD_CLIENT_REQUIREMENT "identifier \"${QVD_USBIPD_DEV_CLIENT_ID}\"")
    message(WARNING "qvd-usbipd: BUILD DE DESARROLLO, el servicio acepta a cualquier proceso firmado con el "
            "identificador '${QVD_USBIPD_DEV_CLIENT_ID}' (tambien ad-hoc). No distribuir.")
else ()
    set(QVD_USBIPD_DEV_BUILD 0)
    set(QVD_USBIPD_CLIENT_REQUIREMENT "${QVD_USBIPD_RELEASE_CLIENT_REQ}")
endif ()
if (QVD_USBIPD_DEV_SERVICE_ID)
    set(QVD_USBIPD_SERVICE_REQUIREMENT "identifier \"${QVD_USBIPD_DEV_SERVICE_ID}\"")
else ()
    set(QVD_USBIPD_SERVICE_REQUIREMENT "${QVD_USBIPD_RELEASE_SERVICE_REQ}")
endif ()
message(STATUS "qvd-usbipd: requisito del cliente: ${QVD_USBIPD_CLIENT_REQUIREMENT}")
string(REPLACE "\\" "\\\\" QVD_USBIPD_CLIENT_REQUIREMENT_ESC "${QVD_USBIPD_CLIENT_REQUIREMENT}")
string(REPLACE "\"" "\\\"" QVD_USBIPD_CLIENT_REQUIREMENT_ESC "${QVD_USBIPD_CLIENT_REQUIREMENT_ESC}")
string(REPLACE "\\" "\\\\" QVD_USBIPD_SERVICE_REQUIREMENT_ESC "${QVD_USBIPD_SERVICE_REQUIREMENT}")
string(REPLACE "\"" "\\\"" QVD_USBIPD_SERVICE_REQUIREMENT_ESC "${QVD_USBIPD_SERVICE_REQUIREMENT_ESC}")
configure_file(qvd_usbipd_config.h.in "${CMAKE_CURRENT_BINARY_DIR}/qvd_usbipd_config.h" @ONLY)
configure_file(com.theqvd.client.usb.plist.in "${CMAKE_CURRENT_BINARY_DIR}/com.theqvd.client.usb.plist" @ONLY)

# usbipdcpp como libreria dinamica (LGPL-3.0): solo el nucleo y el componente
# libusb; sin dispositivos virtuales, ejemplos ni pruebas
set(USBIPDCPP_BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(USBIPDCPP_USE_PKGCONF_ASIO ON CACHE BOOL "" FORCE)
set(USBIPDCPP_BUILD_VIRTUAL_DEVICE OFF CACHE BOOL "" FORCE)
set(USBIPDCPP_BUILD_LIBUSB_COMPONENTS ON CACHE BOOL "" FORCE)
set(USBIPDCPP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(USBIPDCPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${USBIPDCPP_SOURCE_DIR}" usbipdcpp EXCLUDE_FROM_ALL)

add_executable(qvd-usbipd qvd-usbipd.cpp)
target_include_directories(qvd-usbipd PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(qvd-usbipd PRIVATE usbipdcpp usbipdcpp_libusb "-framework IOKit" "-framework CoreFoundation"
                      "-framework Security" "-framework SystemConfiguration")
set_target_properties(qvd-usbipd PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks"
                      BUILD_RPATH "$<TARGET_FILE_DIR:usbipdcpp>")

# Sonda de prueba: solo XPC y el protocolo usbip a mano, sin usbipdcpp
add_executable(qvd-usbipd-probe qvd-usbipd-probe.cpp)
target_include_directories(qvd-usbipd-probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
