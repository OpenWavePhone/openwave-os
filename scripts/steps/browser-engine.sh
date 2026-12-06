#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_browser_engine() (
source "$ROOT/env.sh" --build
prepare_llvm
TARGET="$OPENWAVE_SYSROOT"
JOBS="${OPENWAVE_BUILD_JOBS:-3}"
case "${1:-all}" in
    all|deps|media|engine) ;;
    *) echo "Usage: $0 browser-engine [all|deps|media|engine]" >&2; exit 2 ;;
esac
export PKG_CONFIG_LIBDIR="$TARGET/usr/lib64/pkgconfig:$TARGET/usr/share/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$TARGET"
export PATH="$ROOT/out/browser-build-tools:$ROOT/out/host-nasm/bin:$PATH"

mkdir -p "$ROOT/out"
"$OPENWAVE_SDK/bin/clang" --target=$OPENWAVE_TARGET_TRIPLE --sysroot="$TARGET" \
    -fstack-protector-strong -x c -S -o "$ROOT/out/browser-stack-guard.s" - <<'C'
extern void use_buffer(char *);
void check_guard(void) { char buffer[32]; use_buffer(buffer); }
C
if [[ ${OPENWAVE_TARGET_TRIPLE%%-*} == x86_64 ]] && ! rg -q '%fs:40' "$ROOT/out/browser-stack-guard.s"; then
    echo "Rebuild LLVM with OpenWave TLS stack-guard support before building media libraries." >&2
    exit 1
fi

fetch_tag() {
    local name="$1" url="$2" tag="$3" commit="$4"
    if [[ ! -d "$ROOT/third_party/$name/.git" ]]; then
        git clone --depth 1 --branch "$tag" "$url" "$ROOT/third_party/$name"
    fi
    test "$(git -C "$ROOT/third_party/$name" rev-parse HEAD)" = "$commit"
}
meson_setup() {
    local name="$1" source="$2"
    shift 2
    local reconfigure=()
    if [[ -f "$OPENWAVE_DEPENDENCY_BUILD/$name/build.ninja" ]]; then reconfigure=(--reconfigure); fi
    meson setup "${reconfigure[@]}" "$OPENWAVE_DEPENDENCY_BUILD/$name" "$source" \
        --cross-file "$OPENWAVE_MESON_TOOLCHAIN" --prefix=/usr \
        --libdir=lib64 --buildtype=release "$@"
}

if [[ "${1:-all}" != engine ]]; then
    mkdir -p "$ROOT/third_party" "$ROOT/out"
    if [[ "${1:-all}" != media ]]; then
    fetch_tar nasm-3.02 https://www.nasm.us/pub/nasm/releasebuilds/3.02/nasm-3.02.tar.xz \
        87336eba53b4acfe917424ab5d500d2b0054d9f5148d35c2273ccf2cfb712f0d
    if [[ ! -x "$ROOT/out/host-nasm/bin/nasm" ]]; then
        (cd "$ROOT/third_party/nasm-3.02"; ./configure --prefix="$ROOT/out/host-nasm"; \
            make -j "$JOBS"; make install)
    fi
    fetch_tar dav1d-1.5.4 https://download.videolan.org/pub/videolan/dav1d/1.5.4/dav1d-1.5.4.tar.xz \
        686616b7c69eb88d44459391ab25cac13b6647a3b288835c5784e71c1514a5c5
    meson_setup dav1d-openwave "$ROOT/third_party/dav1d-1.5.4" \
        -Denable_tools=false -Denable_tests=false -Denable_docs=false
    ninja -C "$OPENWAVE_DEPENDENCY_BUILD/dav1d-openwave" -j "$JOBS"
    DESTDIR="$TARGET" meson install -C "$OPENWAVE_DEPENDENCY_BUILD/dav1d-openwave" --no-rebuild

    fetch_tag libavif https://github.com/AOMediaCodec/libavif.git v1.4.2 c5240fc79fe5c2407e10afd35f5505ef6333ea49
    openwave_cmake_configure -S "$ROOT/third_party/libavif" -B "$OPENWAVE_DEPENDENCY_BUILD/libavif-openwave" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib64 \
        -DBUILD_SHARED_LIBS=ON -DAVIF_CODEC_DAV1D=SYSTEM -DAVIF_LIBYUV=OFF \
        -DAVIF_BUILD_APPS=OFF -DAVIF_BUILD_TESTS=OFF
    cmake --build "$OPENWAVE_DEPENDENCY_BUILD/libavif-openwave" --parallel "$JOBS"
    DESTDIR="$TARGET" cmake --install "$OPENWAVE_DEPENDENCY_BUILD/libavif-openwave"

    fetch_tag libvpx https://github.com/webmproject/libvpx.git v1.15.2 d168454ecd099805c675d4a98c66f4891373302a
    mkdir -p "$OPENWAVE_DEPENDENCY_BUILD/libvpx-openwave"
    (cd "$OPENWAVE_DEPENDENCY_BUILD/libvpx-openwave"
        CC="$OPENWAVE_SDK/bin/clang --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$TARGET" \
        CXX="$OPENWAVE_SDK/bin/clang++ --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$TARGET" \
        AR="$OPENWAVE_SDK/bin/llvm-ar" LD="$OPENWAVE_SDK/bin/clang --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$TARGET" \
        STRIP="$OPENWAVE_SDK/bin/llvm-strip" \
        "$ROOT/third_party/libvpx/configure" --target=${OPENWAVE_TARGET_TRIPLE%%-*}-linux-gcc \
            --prefix=/usr --libdir=/usr/lib64 --enable-shared --disable-static \
            --disable-examples --disable-tools --disable-docs --disable-unit-tests
        make -j "$JOBS"
        make DESTDIR="$TARGET" install)

    fi

    fetch_tag gstreamer https://github.com/GStreamer/gstreamer.git 1.28.8 1b2a95a1b72787cda146b46df9605b168e5b683b
    mkdir -p "$ROOT/out/browser-build-tools"
    for tool in glib-mkenums glib-genmarshal; do
        ln -sf "$TARGET/usr/bin/$tool" "$ROOT/out/browser-build-tools/$tool"
    done
    plugins=()
    while IFS= read -r option; do plugins+=("$option"); done < <(python3 - "$ROOT/third_party/gstreamer" <<'PY'
import pathlib, re, sys
common = {'tools', 'tests', 'examples', 'introspection', 'nls', 'doc', 'gtk_doc', 'glib_debug'}
for module in ('gst-plugins-base', 'gst-plugins-good', 'gst-plugins-bad'):
    text = (pathlib.Path(sys.argv[1]) / 'subprojects' / module / 'meson.options').read_text()
    for name in re.findall(r"option\('([^']+)',\s*type\s*:\s*'feature',\s*value\s*:\s*'auto'", text):
        if name not in common:
            print(f'-D{module}:{name}=disabled')
PY
    )
    for option in app audioconvert audiomixer audiorate audioresample audiotestsrc \
        encoding gio playback rawparse subparse tcp typefind videoconvertscale \
        videorate videotestsrc volume alsa opus ogg vorbis gl; do
        plugins+=("-Dgst-plugins-base:$option=enabled")
    done
    for option in audiofx audioparsers autodetect avi deinterlace dtmf flv \
        icydemux id3demux imagefreeze interleave isomp4 law level matroska \
        multifile multipart rtp rtpmanager rtsp udp videobox videocrop \
        videofilter wavparse jpeg png vpx soup; do
        plugins+=("-Dgst-plugins-good:$option=enabled")
    done
    for option in autoconvert codecalpha codectimestamper ivfparse jpegformat \
        mpegtsdemux mpegtsmux proxy rtp sdp subenc videoparsers dtls srtp sctp webrtc hls dash opus; do
        plugins+=("-Dgst-plugins-bad:$option=enabled")
    done
    meson_setup gstreamer-openwave "$ROOT/third_party/gstreamer" \
        -Dauto_features=auto -Dc_args=-mstack-protector-guard=tls \
        -Dbase=enabled -Dgood=enabled -Dbad=enabled \
        -Dugly=disabled -Ddevtools=disabled -Dges=disabled -Drtsp_server=disabled \
        -Dpython=disabled -Dgst-examples=disabled -Dtls=disabled -Dqt5=disabled -Dqt6=disabled \
        -Dlibav=enabled -Dlibnice=enabled -Dwebrtc=enabled -Dorc=enabled \
        -Dtools=enabled -Dtests=disabled -Dexamples=disabled -Dintrospection=disabled \
        -Dgst-plugins-base:gl_api=gles2 -Dgst-plugins-base:gl_platform=egl \
        -Dgst-plugins-base:gl_winsys=egl,surfaceless,gbm \
        -Dgst-plugins-good:soup-version=3 -Dgst-plugins-good:soup-lookup-dep=true \
        -Dgst-plugins-bad:hls-crypto=openssl "${plugins[@]}"
    test "$(git -C "$ROOT/third_party/gstreamer/subprojects/FFmpeg" rev-parse HEAD)" = cde7209117ec2be9da087b9e5f96d48450fdecd2
    test "$(git -C "$ROOT/third_party/gstreamer/subprojects/orc" rev-parse HEAD)" = 141218e37a1da2ffa1f3f1c996092f61782f3235
    local_gudev="$ROOT/third_party/gstreamer/subprojects/libgudev-238"
    if [[ -d "$local_gudev" ]] && ! rg -q -- '-Wl,--export-dynamic' "$local_gudev/gudev/meson.build"; then
        patch -d "$local_gudev" -p1 < "$ROOT/patches/libgudev/libgudev-clang-linker.patch"
    fi
    ninja -C "$OPENWAVE_DEPENDENCY_BUILD/gstreamer-openwave" -j "$JOBS"
    DESTDIR="$TARGET" meson install -C "$OPENWAVE_DEPENDENCY_BUILD/gstreamer-openwave" --no-rebuild
fi
if [[ "${1:-all}" != deps && "${1:-all}" != media ]]; then
    openwave_cmake_configure -S "$ROOT/OceanLauncher/OceanBrowser/WPEWebKit" \
        -B "$OPENWAVE_DEPENDENCY_BUILD/wpe-webkit-openwave-release" -G Ninja \
        -C "$ROOT/cross/openwave-wpe-options.cmake" \
        -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib64 \
        -DCMAKE_PREFIX_PATH="$TARGET/usr" -DQT_HOST_PATH="$OPENWAVE_QT_HOST"
    cmake --build "$OPENWAVE_DEPENDENCY_BUILD/wpe-webkit-openwave-release" --parallel "$JOBS"
    DESTDIR="$TARGET" cmake --install "$OPENWAVE_DEPENDENCY_BUILD/wpe-webkit-openwave-release"
fi

)

build_browser_engine "$@"
