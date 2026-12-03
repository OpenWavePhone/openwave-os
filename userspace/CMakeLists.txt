cmake_minimum_required(VERSION 3.21)
project(OpenWaveUserspace LANGUAGES C CXX)
find_package(OpenWaveSDK REQUIRED COMPONENTS Xml Identity)
install(DIRECTORY dbus/interfaces/ DESTINATION share/dbus-1/interfaces
    FILES_MATCHING PATTERN "*.xml")
add_subdirectory(security/selinux)

add_executable(openwave-bootstrap openrc/bootstrap.c)
target_compile_options(openwave-bootstrap PRIVATE -Wall -Wextra -Werror)
target_link_libraries(openwave-bootstrap PRIVATE openwave-selinux)
set_target_properties(openwave-bootstrap PROPERTIES OUTPUT_NAME init)
install(TARGETS openwave-bootstrap RUNTIME DESTINATION /)

add_subdirectory(logger)
find_package(PkgConfig REQUIRED)
pkg_check_modules(TRASH_GLIB REQUIRED IMPORTED_TARGET glib-2.0)
add_executable(openwave-trash trash/openwave-trash.c)
target_compile_options(openwave-trash PRIVATE -Wall -Wextra -Werror)
target_link_libraries(openwave-trash PRIVATE PkgConfig::TRASH_GLIB)
install(TARGETS openwave-trash RUNTIME DESTINATION /System/Services)
add_executable(openwave-service-guard openrc/service-guard.c)
target_compile_options(openwave-service-guard PRIVATE -Wall -Wextra -Werror)
target_link_libraries(openwave-service-guard PRIVATE openwave-logger)
install(TARGETS openwave-service-guard RUNTIME DESTINATION /System/Services)
add_subdirectory(connectivityd)
add_subdirectory(timed)
add_subdirectory(powerd)
add_subdirectory(audiod)
add_subdirectory(androidd)
add_subdirectory(wallpaperagentd)
add_subdirectory(openwave-portal)
add_subdirectory(xdg-desktop-portal-openwave)
add_subdirectory(promptd)
add_subdirectory(appd)
add_subdirectory(permissiond)

add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../OceanLauncher/OceanLauncher"
                 "OceanLauncher")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../OceanLauncher/OceanSettings"
                 "OceanSettings")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../OceanLauncher/OceanFiles"
                 "OceanFiles")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../OceanLauncher/OceanBrowser"
                 "OceanBrowser")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../OceanLauncher/OceanPhotos"
                 "OceanPhotos")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../OceanLauncher/OceanUnarchiver"
                 "OceanUnarchiver")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/display/kms.json" DESTINATION /etc/openwave)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/waydroid/zz-openwave-waydroid.conf" DESTINATION /etc/dbus-1/system.d)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/waydroid/id.waydro.Container.conf" DESTINATION /usr/share/dbus-1/system.d)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/system/machine-info" DESTINATION /etc)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/system/fstab" DESTINATION /etc)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/system/rc.conf" DESTINATION /etc)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/dbus/openwave-openrc-session.conf" DESTINATION /etc/dbus-1)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/audio/10-openwave-audio.conf"
        DESTINATION /etc/wireplumber/wireplumber.conf.d RENAME 10-openwave.conf)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/network/NetworkManager.conf" DESTINATION /etc/NetworkManager)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/network/avahi-daemon.conf" DESTINATION /etc/avahi)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/audio/99-openwave-pipewire.conf" DESTINATION /etc/alsa/conf.d)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/audio/10-openwave-pipewire.conf" DESTINATION /etc/pipewire/pipewire.conf.d)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/audio/10-openwave-wireplumber.conf"
        DESTINATION /etc/wireplumber/wireplumber.conf.d)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../config/dbus/openwave-session-bus.conf"
        DESTINATION /etc/dbus-1)
