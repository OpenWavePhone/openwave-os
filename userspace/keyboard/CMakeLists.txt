cmake_minimum_required(VERSION 3.21)
project(OpenWaveKeyboard LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT OPENWAVE_KEYBOARD_DEPS)
    message(FATAL_ERROR "OPENWAVE_KEYBOARD_DEPS must point at the Qt Virtual Keyboard staging prefix")
endif()
list(APPEND CMAKE_FIND_ROOT_PATH "${OPENWAVE_KEYBOARD_DEPS}")
list(APPEND CMAKE_PREFIX_PATH "/usr")
set(QML_IMPORT_PATH "${OPENWAVE_KEYBOARD_DEPS}/usr/qml" CACHE STRING "" FORCE)

find_package(Qt6 REQUIRED COMPONENTS Core Gui GuiPrivate Qml Quick WaylandClient WaylandClientPrivate)
find_package(Qt6VirtualKeyboard REQUIRED)
find_package(Qt6VirtualKeyboardQml REQUIRED)
find_package(Qt6VirtualKeyboardSettings REQUIRED)

set(KEYBOARD_PRIVATE_DIR "/System/Services/com.openwave.keyboard" CACHE PATH "")

qt_add_executable(openwave-keyboard
    src/main.cpp
    src/inputplugin.cpp
    src/inputplugin.h
    src/inputmethod.cpp
    src/inputmethod_p.h
    src/layershell.cpp
    src/layershell.h
)

qt_add_qml_module(openwave-keyboard
    URI org.openwave.keyboard
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES qml/Main.qml
    SOURCES
        src/inputlisteneritem.cpp
        src/inputlisteneritem.h
        src/layerpanelwindow.cpp
        src/layerpanelwindow.h
        src/keyboardsettings.cpp
        src/keyboardsettings.h
    NO_PLUGIN
)

qt6_generate_wayland_protocol_client_sources(openwave-keyboard
    FILES "${CMAKE_SYSROOT}/usr/share/wayland-protocols/unstable/input-method/input-method-unstable-v1.xml"
          "${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml")

target_include_directories(openwave-keyboard PRIVATE src)
target_compile_options(openwave-keyboard PRIVATE -include wayland-client-protocol.h)
target_compile_definitions(openwave-keyboard PRIVATE
    OPENWAVE_KEYBOARD_PRIVATE_DIR="${KEYBOARD_PRIVATE_DIR}")

target_link_libraries(openwave-keyboard PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::GuiPrivate
    Qt6::Qml
    Qt6::Quick
    Qt6::WaylandClient
    Qt6::WaylandClientPrivate
    Qt6::VirtualKeyboard
    Qt6::VirtualKeyboardQml
    Qt6::VirtualKeyboardSettings)

set_target_properties(openwave-keyboard PROPERTIES
    INSTALL_RPATH "${KEYBOARD_PRIVATE_DIR}/lib"
    BUILD_WITH_INSTALL_RPATH OFF)

install(TARGETS openwave-keyboard RUNTIME DESTINATION "${KEYBOARD_PRIVATE_DIR}/bin")
install(DIRECTORY "${OPENWAVE_KEYBOARD_DEPS}/usr/lib64/"
    DESTINATION "${KEYBOARD_PRIVATE_DIR}/lib"
    FILES_MATCHING PATTERN "libQt6VirtualKeyboard*.so*"
    PATTERN "cmake" EXCLUDE
    PATTERN "pkgconfig" EXCLUDE)
install(DIRECTORY "${OPENWAVE_KEYBOARD_DEPS}/usr/plugins/"
    DESTINATION "${KEYBOARD_PRIVATE_DIR}/plugins")
install(DIRECTORY "${OPENWAVE_KEYBOARD_DEPS}/usr/qml/"
    DESTINATION "${KEYBOARD_PRIVATE_DIR}/qml"
    PATTERN "*.qmltypes" EXCLUDE)
install(FILES com.openwave.keyboard.service DESTINATION /usr/lib/systemd/system)
install(FILES com.openwave.keyboard.preset DESTINATION /usr/lib/systemd/system-preset
    RENAME 50-com.openwave.keyboard.preset)
install(DIRECTORY styles/Droplet/
    DESTINATION "${KEYBOARD_PRIVATE_DIR}/qml/QtQuick/VirtualKeyboard/Styles/Droplet")
