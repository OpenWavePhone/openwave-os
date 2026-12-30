# OpenWave Qt patches

`qtbase-multimap-remove.patch` makes `QMultiMap::remove(key, value)` start at the first entry for a key.
Qt 6.10.3 uses `std::multimap::find` for that, and the toolchain's libc++ 23 can return a later entry,
so removal silently fails and the Wayland compositor keeps pointers to destroyed windows.
Qt 6.11.1 fixes the same function (QTBUG-145621).

`qtbase-qsimd-stdlib.patch` includes `<stdlib.h>` for `getenv` in `qsimd.cpp`. On x86_64 another header
brings it in; on ARM64 with libc++ nothing does, and the file does not compile.

`qtbase-input-device-twice.patch` closes an input device before opening it again. The Android container's
`ueventd` announces every device a second time when it starts, and Qt then read the keyboard twice, so each
key typed two letters.

`//build/host/qt_source` applies them to a copy of the Qt source before the GN Qt builds.
