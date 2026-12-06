#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_check_deps() (
    source "$ROOT/env.sh" --build
    local missing=0 norecipe=0 name file producer found dir
    while IFS='|' read -r name file producer; do
        [[ -z "$name" ]] && continue
        found=0
        for dir in usr/lib64 usr/lib lib64 lib; do [[ -e "$OPENWAVE_SYSROOT/$dir/$file" ]] && found=1; done
        if ((found)); then status=present; else status=MISSING; missing=$((missing + 1)); fi
        [[ "$producer" == "no recipe"* ]] && norecipe=$((norecipe + 1))
        printf '%-16s %-8s %s\n' "$name" "$status" "$producer"
    done <<'DEPS'
glibc|libc.so.6|ninja sysroot
libc++|libc++.so.1|ninja llvm / sysroot
glib|libglib-2.0.so|ninja browser-engine-deps (GStreamer's glib subproject)
gstreamer|libgstreamer-1.0.so|ninja browser-engine-deps
wpe-webkit|libWPEWebKit-2.0.so|ninja browser-engine-engine
mesa (EGL/GLES/gbm)|libEGL.so|ninja graphics
wayland|libwayland-client.so|ninja graphics (scripts/build-mesa.sh)
libdrm|libdrm.so|ninja graphics
xkbcommon|libxkbcommon.so|ninja qtwayland
libdbus|libdbus-1.so|ninja libdbus
libudev / libgudev|libgudev-1.0.so|ninja udev
libmnl|libmnl.so|ninja libmnl
libselinux|libselinux.so|ninja selinux
libcap|libcap.so|ninja bubblewrap
Qt Core|libQt6Core.so.6|ninja qt
QtWayland|libQt6WaylandCompositor.so.6|ninja qtwayland
alsa|libasound.so|ninja audio
pipewire|libpipewire-0.3.so|ninja audio
openssl|libssl.so|ninja base-libs
libcrypto|libcrypto.so|ninja base-libs
pcre2|libpcre2-8.a|ninja base-libs
libxcrypt|libcrypt.so|ninja base-libs
libffi|libffi.so|ninja base-libs
libpng|libpng16.so|ninja base-libs
libjpeg|libjpeg.so|ninja base-libs
libxml2|libxml2.so|no recipe and no source in third_party
sqlite3|libsqlite3.so|no recipe and no source in third_party
libpsl|libpsl.so|no recipe and no source in third_party
nghttp2|libnghttp2.so|no recipe and no source in third_party
libsoup|libsoup-3.0.so|no recipe and no source in third_party
DEPS
    echo
    echo "$missing missing; $norecipe libraries have no recipe in this repository"
    (( missing == 0 ))
)

build_check_deps "$@"
