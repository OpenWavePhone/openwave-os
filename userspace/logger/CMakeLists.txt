add_library(openwave-logger STATIC liblogger.c)
target_include_directories(openwave-logger PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(openwave-logger PRIVATE -Wall -Wextra -Werror)
set_target_properties(openwave-logger PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(openwave-logger-record STATIC record.c query.c)
target_include_directories(openwave-logger-record PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(openwave-logger-record PRIVATE -Wall -Wextra -Werror)

add_executable(loggerd loggerd.c)
target_compile_options(loggerd PRIVATE -Wall -Wextra -Werror)
target_link_libraries(loggerd PRIVATE openwave-logger-record openwave-logger)
install(TARGETS loggerd RUNTIME DESTINATION /System/Services)

add_executable(loggerctl loggerctl.c)
target_compile_options(loggerctl PRIVATE -Wall -Wextra -Werror)
target_link_libraries(loggerctl PRIVATE openwave-logger-record)
install(TARGETS loggerctl RUNTIME DESTINATION /System/Services)

find_package(PkgConfig REQUIRED)
pkg_check_modules(DBUS1 REQUIRED IMPORTED_TARGET dbus-1)
add_executable(diagbridge diagbridge.c)
target_compile_options(diagbridge PRIVATE -Wall -Wextra -Werror)
target_link_libraries(diagbridge PRIVATE openwave-logger-record PkgConfig::DBUS1)
install(TARGETS diagbridge RUNTIME DESTINATION /System/Services)

install(DIRECTORY DESTINATION /var/log/openwave
    DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
