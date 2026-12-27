# OpenWave hwcomposer plugin patch

For the commit pinned in `scripts/sources.json`. `//build/third_party/qt-qpa-hwcomposer` applies it to a copy.

`0001-openwave-qt-6.10.patch` follows a private header that Qt 6.10 renamed, matches eudev's older
`udev_device_set_sysattr_value` signature, asks for the private Qt modules by name, stops linking Qt's Wayland compositor library, which the plugin does not use,
and installs into the plugin directory that Qt reports.
