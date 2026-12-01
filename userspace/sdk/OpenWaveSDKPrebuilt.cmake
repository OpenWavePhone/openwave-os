get_filename_component(_openwave_prebuilt_root "${CMAKE_CURRENT_LIST_DIR}/../../../sysroot/${_openwave_triple}/usr" ABSOLUTE)
function(_openwave_prebuilt_qml_module name library uri path links)
    if(TARGET OpenWave::${name} OR NOT EXISTS "${_openwave_prebuilt_root}/lib64/lib${library}.so.0.1.0")
        return()
    endif()
    add_library(OpenWave::${name} SHARED IMPORTED)
    set_property(TARGET OpenWave::${name} APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
    set_target_properties(OpenWave::${name} PROPERTIES
        IMPORTED_LOCATION_RELEASE "${_openwave_prebuilt_root}/lib64/lib${library}.so.0.1.0"
        IMPORTED_SONAME_RELEASE "lib${library}.so.0"
        INTERFACE_COMPILE_FEATURES "cxx_std_17"
        INTERFACE_INCLUDE_DIRECTORIES "${_openwave_prebuilt_root}/include;${_openwave_prebuilt_root}/include/OpenWave"
        INTERFACE_LINK_LIBRARIES "${links}"
        _qt_qml_backing_library_and_plugin_are_same_target "FALSE"
        _qt_qml_module_class_name "OpenWave_${name}Plugin"
        _qt_qml_module_has_plugin "TRUE"
        _qt_qml_module_installed_plugin_target "${library}plugin"
        _qt_qml_module_installed_qmldir_path ""
        _qt_qml_module_is_backing_target "TRUE"
        _qt_qml_module_plugin_target "${library}plugin"
        _qt_qml_module_target_path "${path}"
        _qt_qml_module_uri "${uri}"
        _qt_qml_module_version "1.0")
    set(OpenWaveSDK_${name}_FOUND TRUE PARENT_SCOPE)
endfunction()
_openwave_prebuilt_qml_module(Theme openwave-theme OpenWave.Theme OpenWave/Theme "Qt6::Core;Qt6::Gui;Qt6::Qml")
_openwave_prebuilt_qml_module(Controls openwave-controls OpenWave.Controls OpenWave/Controls "Qt6::Core;Qt6::Qml")
_openwave_prebuilt_qml_module(Application openwave-application OpenWave.Application OpenWave/Application "OpenWave::Fonts;OpenWave::Theme;Qt6::Core;Qt6::Gui;Qt6::Qml;Qt6::Quick")
unset(_openwave_prebuilt_root)
