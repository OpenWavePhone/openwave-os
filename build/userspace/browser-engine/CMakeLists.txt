cmake_minimum_required(VERSION 3.20)
project(openwave-engine-launcher C)

add_executable(openwave-engine-launcher "${OPENWAVE_ENGINE_LAUNCHER_SOURCE}")
target_compile_options(openwave-engine-launcher PRIVATE -Wall -Wextra -Werror)
set_target_properties(openwave-engine-launcher PROPERTIES C_STANDARD 11)
foreach(helper WPEWebProcess WPENetworkProcess WPEGPUProcess)
    install(PROGRAMS "$<TARGET_FILE:openwave-engine-launcher>"
        DESTINATION /usr/libexec/wpe-webkit-2.0 RENAME ${helper})
endforeach()
