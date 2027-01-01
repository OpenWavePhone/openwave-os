set(_OPENWAVE_BUNDLE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# The manifest generator runs on this computer. The project's own compiler makes programs for the phone.
if(DEFINED ENV{OPENWAVE_HOST_CXX})
    set(OPENWAVE_HOST_CXX "$ENV{OPENWAVE_HOST_CXX}" CACHE FILEPATH "C++ compiler for programs that run on this computer")
endif()
find_program(OPENWAVE_HOST_CXX NAMES c++ g++ clang++ REQUIRED)

set(OPENWAVE_BUNDLE_DIRECTORIES bin sbin lib lib64 plugins qml
    resources resources/images resources/sounds resources/fonts
    share share/icons share/translations share/data)

function(_openwave_manifest_generator program)
    set(generator "${CMAKE_BINARY_DIR}/CMakeFiles/openwave-bundle-manifest")
    set(${program} "${generator}" PARENT_SCOPE)
    if(TARGET openwave_bundle_manifest)
        return()
    endif()
    add_custom_command(OUTPUT "${generator}"
        COMMAND "${CMAKE_COMMAND}" -E env --unset=CPATH --unset=C_INCLUDE_PATH --unset=CPLUS_INCLUDE_PATH --unset=LIBRARY_PATH
                "${OPENWAVE_HOST_CXX}" -std=c++17 -o "${generator}" "${_OPENWAVE_BUNDLE_DIR}/bundle-manifest.cpp"
        DEPENDS "${_OPENWAVE_BUNDLE_DIR}/bundle-manifest.cpp" "${_OPENWAVE_BUNDLE_DIR}/bundle-manifest.h"
        COMMENT "Compiling the manifest generator" VERBATIM)
    add_custom_target(openwave_bundle_manifest DEPENDS "${generator}")
endfunction()

function(openwave_install_bundle target id)
    cmake_parse_arguments(BUNDLE "SYSTEM" "" "" ${ARGN})
    set(bundle "/Applications/${id}")
    set(generator_options "")
    if(BUNDLE_SYSTEM)
        set(bundle "/System/Applications/${id}")
        set(generator_options --system)
    endif()
    set(declaration "${CMAKE_CURRENT_SOURCE_DIR}/Application.toml")
    if(NOT EXISTS "${declaration}")
        message(FATAL_ERROR "${id}: Application.toml is missing next to ${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
    endif()
    set(manifest "${CMAKE_CURRENT_BINARY_DIR}/${id}.manifest.json")
    set(desktop "${CMAKE_CURRENT_BINARY_DIR}/${id}.desktop")
    _openwave_manifest_generator(generator)
    add_custom_command(OUTPUT "${manifest}" BYPRODUCTS "${desktop}"
        COMMAND "${generator}" "${declaration}" "${manifest}" ${generator_options} --desktop "${desktop}"
        DEPENDS "${declaration}" "${generator}" openwave_bundle_manifest
        COMMENT "Generating the manifest of ${id} from Application.toml" VERBATIM)
    add_custom_target(${target}_manifest ALL DEPENDS "${manifest}")
    add_dependencies(${target} ${target}_manifest)
    set_target_properties(${target} PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE
        INSTALL_RPATH "${bundle}/lib;${bundle}/lib64;/usr/lib64;/usr/lib")
    install(TARGETS ${target} RUNTIME DESTINATION "${bundle}/bin")
    install(FILES "${declaration}" DESTINATION "${bundle}")
    install(FILES "${manifest}" DESTINATION "${bundle}" RENAME manifest.json)
    if(BUNDLE_SYSTEM)
        install(FILES "${desktop}" DESTINATION "${bundle}/share/applications" OPTIONAL)
    endif()
    foreach(directory ${OPENWAVE_BUNDLE_DIRECTORIES})
        install(DIRECTORY DESTINATION "${bundle}/${directory}")
    endforeach()
endfunction()
