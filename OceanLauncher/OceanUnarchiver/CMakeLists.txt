cmake_minimum_required(VERSION 3.21)
project(OceanUnarchiver VERSION 0.1 LANGUAGES C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
include(GNUInstallDirs)
find_package(OpenWaveSDK REQUIRED COMPONENTS Identity)

set(OPENWAVE_LIBZIP_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../../third_party/libzip-1.12.1" CACHE PATH "libzip source tree")
set(BUILD_SHARED_LIBS OFF)
set(LIBZIP_DO_INSTALL OFF)
set(ENABLE_COMMONCRYPTO OFF)
set(ENABLE_GNUTLS OFF)
set(ENABLE_MBEDTLS OFF)
set(ENABLE_WINDOWS_CRYPTO OFF)
set(ENABLE_OPENSSL ON)
set(ENABLE_BZIP2 OFF)
set(ENABLE_LZMA ON)
set(ENABLE_ZSTD ON)
set(BUILD_TOOLS OFF)
set(BUILD_REGRESS OFF)
set(BUILD_OSSFUZZ OFF)
set(BUILD_EXAMPLES OFF)
set(BUILD_DOC OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
find_package(zstd 1.4.0 REQUIRED)
if(NOT TARGET zstd::libzstd_static)
    add_library(zstd::libzstd_static INTERFACE IMPORTED)
    target_link_libraries(zstd::libzstd_static INTERFACE zstd::libzstd_shared)
endif()
add_subdirectory("${OPENWAVE_LIBZIP_SOURCE}" libzip EXCLUDE_FROM_ALL)

find_package(PkgConfig REQUIRED)
pkg_check_modules(UNARCHIVER_GIO REQUIRED IMPORTED_TARGET gio-2.0 gio-unix-2.0)

add_library(ocean-unarchive STATIC unarchive.c unarchive.h)
target_compile_options(ocean-unarchive PRIVATE -Wall -Wextra -Werror)
target_link_libraries(ocean-unarchive PUBLIC zip PkgConfig::UNARCHIVER_GIO)

add_executable(appOceanUnarchiver main.c)
target_compile_options(appOceanUnarchiver PRIVATE -Wall -Wextra -Werror)
target_link_libraries(appOceanUnarchiver PRIVATE ocean-unarchive OpenWave::Identity)
set_target_properties(appOceanUnarchiver PROPERTIES
    OUTPUT_NAME ocean-unarchiver
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "/System/Applications/com.openwave.unarchiver/lib;/System/Applications/com.openwave.unarchiver/lib64"
)

add_executable(ocean-unarchive-test EXCLUDE_FROM_ALL tests/unarchive_test.c)
target_compile_options(ocean-unarchive-test PRIVATE -Wall -Wextra -Werror -Wno-missing-field-initializers)
target_link_libraries(ocean-unarchive-test PRIVATE ocean-unarchive)

install(FILES com.openwave.unarchiver.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES "${OPENWAVE_LIBZIP_SOURCE}/LICENSE" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/ocean-unarchiver/libzip)

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/OpenWaveBundle.cmake")
openwave_install_bundle(appOceanUnarchiver com.openwave.unarchiver SYSTEM)
install(FILES assets/icon.svg DESTINATION /System/Applications/com.openwave.unarchiver/share/icons)
