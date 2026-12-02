cmake_minimum_required(VERSION 3.16)
project(QVD_Client LANGUAGES CXX)

if (APPLE)
    enable_language(OBJCXX)
    set(PLATFORM_SOURCES macdock.mm macdock.h)
endif()

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if (LINUX)
    # We only need icons on Linux
    list(APPEND ICON_SIZES 1024 512 256 128 64 32 16)
endif()

# QtCreator supports the following variables for Android, which are identical to qmake Android variables.
# Check https://doc.qt.io/qt/deployment-android.html for more information.
# They need to be set before the find_package( ...) calls below.

#if(ANDROID)
#    set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
#    if (ANDROID_ABI STREQUAL "armeabi-v7a")
#        set(ANDROID_EXTRA_LIBS
#            ${CMAKE_CURRENT_SOURCE_DIR}/path/to/libcrypto.so
#            ${CMAKE_CURRENT_SOURCE_DIR}/path/to/libssl.so)
#    endif()
#endif()

find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets LinguistTools Network Charts REQUIRED)
find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets LinguistTools Network Charts REQUIRED)

#set(TS_FILES QVD_Client_en_US.ts)
file(GLOB TS_FILES "${PROJECT_SOURCE_DIR}/i18n/*.ts")

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)


# Use ImageMagick to generate icons in all sizes
foreach(SIZE IN LISTS ICON_SIZES )
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/icons/hicolor/${SIZE}x${SIZE}/apps/")
    add_custom_command(
        OUTPUT "icons/hicolor/${SIZE}x${SIZE}/apps/qvdclient.png"
        COMMAND convert -resize "${SIZE}x${SIZE}" "${CMAKE_CURRENT_SOURCE_DIR}/pixmaps/qvd.svg" "${CMAKE_CURRENT_BINARY_DIR}/icons/hicolor/${SIZE}x${SIZE}/apps/qvdclient.png"
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/icons/hicolor/${SIZE}x${SIZE}/apps/"
        VERBATIM
    )


    list(APPEND ICONS "icons/hicolor/${SIZE}x${SIZE}/apps/qvdclient.png")
endforeach()

set(COMMON_SOURCES
    commandlineparser.cpp
    qvdclienturiparser.cpp
    handleqvdclienturi.cpp
    configloader.cpp
    connectionstatistics.cpp
    connectionstatistics.ui
    connectionstatisticschart.cpp
    images.qrc
    listdialog.cpp
    main.cpp
    logging.cpp
    guihelpers.cpp
    mainwindow.cpp
    mainwindow.ui
    passwordstore.cpp
    passwordstore.h
    movingaverage.cpp
    qvdchecklistview.cpp
    sslerrordialog.cpp
    usbdevicelistmodel.cpp
    versioninfo.cpp
    envloader.cpp
    mainwindow.ui
    icon.rc
    images.qrc
    sslcerthandler.cpp
    qvdapi.cpp
)

set_source_files_properties(${TS_FILES} PROPERTIES OUTPUT_LOCATION "${CMAKE_CURRENT_BINARY_DIR}/i18n")
qt_add_translation(QM_FILES ${TS_FILES})
list(LENGTH TS_FILES LANGCOUNT)
list(LENGTH ICONS ICONCOUNT)

message(STATUS "Will generate translations for ${LANGCOUNT} languages.")
message(STATUS "Will generate icons in ${ICONCOUNT} sizes.")

set(PROJECT_SOURCES
    ${COMMON_SOURCES}
    ${PLATFORM_SOURCES}
    ${QM_FILES}
    ${ICONS}
    ${CMAKE_CURRENT_BINARY_DIR}/version.rc
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(QVD_Client
        ${PROJECT_SOURCES}
    )
else()
    if(ANDROID)
        add_library(QVD_Client SHARED
            ${PROJECT_SOURCES}
        )
    else()
        add_executable(QVD_Client WIN32
            ${PROJECT_SOURCES}
        )
    endif()

#    qt5_create_translation(QM_FILES ${CMAKE_BINARY_DIR} ${TS_FILES})
endif()

set_property(TARGET QVD_Client PROPERTY CXX_STANDARD 17)
set_property(TARGET QVD_Client PROPERTY CXX_STANDARD_REQUIRED ON)

target_include_directories(QVD_Client PRIVATE ${libqvdclient_INCLUDE_DIRS})
target_link_directories(QVD_Client PRIVATE ${libqvdclient_LIB_DIRS})

# With BUILD_STATIC_QVDCLIENT the client binary embeds libqvdclient.a instead
# of depending on libqvdclient.so at runtime (issue #46, point 2).
if (BUILD_STATIC_QVDCLIENT)
    set(QVDCLIENT_LINK_TARGET qvdclient_static)
else()
    set(QVDCLIENT_LINK_TARGET qvdclient)
endif()

if (APPLE)
    target_link_libraries(QVD_Client PRIVATE "-framework Cocoa" "-framework Security" "-framework CoreFoundation")
    # Logo vectorial nitido en pantallas Retina (solo macOS: no cambia el paquete de Windows)
    find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Svg REQUIRED)
    target_link_libraries(QVD_Client PRIVATE Qt${QT_VERSION_MAJOR}::Svg)
endif()
target_link_libraries(QVD_Client PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Charts ${QVDCLIENT_LINK_TARGET})
if(WIN32)
    target_link_libraries(QVD_Client PRIVATE crypt32)
endif()

if (BUILD_STATIC_QVDCLIENT AND UNIX AND NOT APPLE)
    # Also drop the runtime dependency on the compiler support libs
    target_link_options(QVD_Client PRIVATE -static-libgcc -static-libstdc++)
endif()

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/i18n/
    DESTINATION share/QVD_Client/i18n
    FILES_MATCHING PATTERN "*.qm")

install(TARGETS QVD_Client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if (APPLE)
    install(FILES "pixmaps/qvd.icns" TYPE DATA )
endif()

install(FILES "com.theqvd.client.desktop" DESTINATION "share/applications")

# Install icon to standard location
install(FILES "pixmaps/qvd.svg" DESTINATION "share/icons/hicolor/scalable/apps" RENAME "qvdclient.svg")
# Also install icon to legacy pixmaps directory for compatibility
install(FILES "pixmaps/qvd.svg" DESTINATION "share/pixmaps" RENAME "qvdclient.svg")
#install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/icons" DESTINATION "share")

set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "QVD Client")
set(CPACK_PACKAGE_VENDOR "Qindel Group")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "QVD remote desktop client")
set(CPACK_PACKAGE_DESCRIPTION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../../README.md")
set(CPACK_PACKAGE_FILE_NAME "QVD Client")
set(CPACK_PACKAGE_VERSION "${QVD_VERSION_FULL}")

set(CMAKE_PROJECT_HOMEPAGE_URL "https://theqvd.com/")

set(CPACK_PACKAGE_ICON "${CMAKE_CURRENT_SOURCE_DIR}/pixmaps/qvd.icns")
set(CPACK_BUNDLE_ICON "${CMAKE_CURRENT_SOURCE_DIR}/pixmaps/qvd.icns")
set(CPACK_BUNDLE_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/../../LICENSE")
set(CPACK_PACKAGE_VERSION_MAJOR "${QVD_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${QVD_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${QVD_VERSION_REVISION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "QVD_Client")
set(CPACK_PACKAGE_EXECUTABLES "QVD_Client" "QVD_Client")
set(CPACK_THREADS 0)






set(CPACK_SET_DESTDIR true)
set(CPACK_INSTALL_PREFIX "/usr")

# Debian package support
set(CPACK_PACKAGE_CONTACT "The QVD Team <qvd@qindel.com>")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "The QVD Team <qvd@qindel.com>")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS "ON")
set(CPACK_DEBIAN_PACKAGE_GENERATE_SHLIBS_POLICY ">=")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "nxproxy (>= 3.5.99.26), libqt5charts5 (>= 5.15.0)")
set(CPACK_DEBIAN_PACKAGE_SECTION "web")

# RedHat package support. Dependencies are automatically detected
set(CPACK_RPM_PACKAGE_GROUP "Applications/Internet")
set(CPACK_RPM_PACKAGE_RELEASE "1")
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0")
set(CPACK_RPM_PACKAGE_RELOCATABLE 0)
set(CPACK_RPM_PACKAGE_AUTOREQ yes)
set(CPACK_RPM_PACKAGE_REQUIRES "nxproxy >= 3.5.99.26")


#set(CPACK_GENERATOR "Bundle;TXZ")

set(CPACK_BUNDLE_NAME "QVD Client")
#install(CODE "
#include(InstallRequiredSystemLibraries)
#include(BundleUtilities)
#message(status, \"Fixup: ${CMAKE_INSTALL_PREFIX}/${CMAKE_PROJECT_NAME}\")
#FIXUP_BUNDLE(\"${CMAKE_INSTALL_PREFIX}/${CMAKE_PROJECT_NAME}\" \"\" \"\")
#")

include(CPack)

