# OpenWave libgudev patch

`libgudev-clang-linker.patch` changes libgudev 238's `-export-dynamic` link
argument to `-Wl,--export-dynamic`, which LLD accepts through Clang. `build-openwave browser-engine deps`
applies it idempotently to `third_party/gstreamer/subprojects/libgudev-238` before building GStreamer
for the browser engine.
