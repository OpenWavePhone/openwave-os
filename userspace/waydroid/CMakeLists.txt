cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(OpenWaveAndroid VERSION 1.0.0 LANGUAGES C)
endif()

add_executable(waydroidd waydroidd.c)
target_compile_options(waydroidd PRIVATE -Wall -Wextra -Werror)
install(TARGETS waydroidd RUNTIME DESTINATION libexec)

add_executable(waydroid-dnsmasq dnsmasq-log.c)
set_target_properties(waydroid-dnsmasq PROPERTIES OUTPUT_NAME dnsmasq)
target_compile_options(waydroid-dnsmasq PRIVATE -Wall -Wextra -Werror)
install(TARGETS waydroid-dnsmasq RUNTIME DESTINATION libexec/openwave-waydroid)

add_subdirectory(mount-helper)

foreach(helper
        "prepare_binder.py:binder.py" "configure_windows.py:windows.py" "android_first_run.py:first-run.py"
        "share_storage.py:share.py" "install_home.py:home.py" "android_apps.py:android-apps"
        "install_apk.py:android-install" "mount_dispatch.py:mount" "mount_dispatch.py:umount")
    string(REPLACE ":" ";" helper "${helper}")
    list(GET helper 0 source)
    list(GET helper 1 name)
    install(PROGRAMS "${source}" DESTINATION libexec/openwave-waydroid RENAME "${name}")
endforeach()
install(FILES NoLauncher/TINH.apk DESTINATION share/openwave-waydroid RENAME tinh.apk)
