add_executable(openwave-android-agent androidd.c ../appd/uninstall-storage.c)
target_compile_options(openwave-android-agent PRIVATE -Wall -Wextra -Werror)
target_include_directories(openwave-android-agent PRIVATE
    "${CMAKE_SYSROOT}/usr/include/glib-2.0"
    "${CMAKE_SYSROOT}/usr/lib64/glib-2.0/include")
target_link_libraries(openwave-android-agent PRIVATE gio-2.0 gobject-2.0 glib-2.0)
set_target_properties(openwave-android-agent PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "/usr/lib64;/usr/lib")
install(TARGETS openwave-android-agent RUNTIME DESTINATION /usr/libexec)
install(PROGRAMS openwave-android-start DESTINATION /usr/libexec)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../../config/dbus/org.openwave.Android.conf" DESTINATION share/dbus-1/system.d)
install(FILES assets/icon.svg DESTINATION /usr/share/openwave-android)
