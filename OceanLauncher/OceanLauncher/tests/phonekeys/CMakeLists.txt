cmake_minimum_required(VERSION 3.21)

project(OceanPhoneKeysTests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Gui Test)
enable_testing()

add_executable(tst_phonekeys tst_phonekeys.cpp
    ../../PhoneKeys.cpp ../../PhoneKeys.h)
target_include_directories(tst_phonekeys PRIVATE ../..)
target_link_libraries(tst_phonekeys PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME tst_phonekeys COMMAND tst_phonekeys)
set_tests_properties(tst_phonekeys PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
