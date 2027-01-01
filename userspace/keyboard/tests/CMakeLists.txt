cmake_minimum_required(VERSION 3.21)
project(OpenWaveKeyboardTests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Test Qml Quick)

# The real window, settings and style. Only the link to the text field is replaced
qt_add_executable(keyboard-size-tests tst_size.cpp)
qt_add_qml_module(keyboard-size-tests
    URI org.openwave.keyboard
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    NO_PLUGIN
    SOURCES
        inputlisteneritem.h
        ../src/layerpanelwindow.cpp
        ../src/layerpanelwindow.h
        ../src/keyboardsettings.cpp
        ../src/keyboardsettings.h
)
target_include_directories(keyboard-size-tests PRIVATE . ../src)
target_compile_definitions(keyboard-size-tests PRIVATE
    KEYBOARD_QML="${CMAKE_CURRENT_SOURCE_DIR}/../qml/Main.qml"
    KEYBOARD_STYLES="${CMAKE_CURRENT_BINARY_DIR}/imports")
target_link_libraries(keyboard-size-tests PRIVATE Qt6::Test Qt6::Qml Qt6::Quick)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/imports/QtQuick/VirtualKeyboard/Styles")
file(CREATE_LINK "${CMAKE_CURRENT_SOURCE_DIR}/../styles/Droplet"
    "${CMAKE_CURRENT_BINARY_DIR}/imports/QtQuick/VirtualKeyboard/Styles/Droplet" SYMBOLIC)

enable_testing()
add_test(NAME keyboard-size COMMAND keyboard-size-tests)
