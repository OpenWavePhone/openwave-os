#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_audio() (

source "$ROOT/env.sh" --build
prepare_llvm
TARGET="$OPENWAVE_SYSROOT"
if [[ "${1:-all}" != engine ]]; then
    bash "$ROOT/scripts/build-mesa.sh"
fi
JOBS="${OPENWAVE_BUILD_JOBS:-4}"
mkdir -p "$ROOT/out" "$ROOT/third_party"

fetch_tag() {
    local directory="$1" repository="$2" tag="$3" commit="$4"
    if [[ ! -d "$ROOT/third_party/$directory/.git" ]]; then
        git clone --depth 1 --branch "$tag" "$repository" \
            "$ROOT/third_party/$directory"
    fi
    if [[ "$(git -C "$ROOT/third_party/$directory" rev-parse HEAD)" != "$commit" ]]; then
        echo "Unexpected source revision for $directory" >&2
        exit 1
    fi
}

fetch_tag alsa-lib https://github.com/alsa-project/alsa-lib.git v1.2.16 \
    08b532cd3da9ac8f683bcb4e4beb9b74c39c1782
fetch_tag pipewire https://gitlab.freedesktop.org/pipewire/pipewire.git 1.4.9 \
    fd60e04525f3a04d90bf50085222e0cc9139b4a4
fetch_tag wireplumber https://gitlab.freedesktop.org/pipewire/wireplumber.git 0.5.18 \
    81606cbb32d29df20147d1b68b662c1082654d81

PATCH="$ROOT/patches/pipewire/pipewire-1.4.9-clang-const.patch"
if ! git -C "$ROOT/third_party/pipewire" apply --reverse --check "$PATCH" 2>/dev/null; then
    git -C "$ROOT/third_party/pipewire" apply --check "$PATCH"
    git -C "$ROOT/third_party/pipewire" apply "$PATCH"
fi

AUDIO_ACCESS_PATCH="$ROOT/patches/pipewire/pipewire-1.4.9-openwave-app-access.patch"
if ! git -C "$ROOT/third_party/pipewire" apply --reverse --check "$AUDIO_ACCESS_PATCH" 2>/dev/null; then
    git -C "$ROOT/third_party/pipewire" apply --check "$AUDIO_ACCESS_PATCH"
    git -C "$ROOT/third_party/pipewire" apply "$AUDIO_ACCESS_PATCH"
fi

if [[ -x "$ROOT/out/host-tools/bin/gdbus-codegen" ]]; then
    export PATH="$ROOT/out/host-tools/bin:$PATH"
fi

export PKG_CONFIG_LIBDIR="$TARGET/usr/lib64/pkgconfig:$TARGET/usr/share/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$TARGET"
export CC="$OPENWAVE_SDK/bin/clang --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$TARGET"
export AR="$OPENWAVE_SDK/bin/llvm-ar"
export RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib"
export STRIP="$OPENWAVE_SDK/bin/llvm-strip"

if [[ ! -x "$ROOT/third_party/alsa-lib/configure" ]]; then
    (cd "$ROOT/third_party/alsa-lib" && \
        PATH="$ROOT/out/host-autotools/bin:$PATH" autoreconf -fi)
fi
mkdir -p "$OPENWAVE_DEPENDENCY_BUILD/alsa-lib"
(
    cd "$OPENWAVE_DEPENDENCY_BUILD/alsa-lib"
    "$ROOT/third_party/alsa-lib/configure" \
        --host="$OPENWAVE_AUTOTOOLS_HOST" --build=x86_64-pc-linux-gnu \
        --prefix=/usr --libdir=/usr/lib64 --disable-static --enable-shared \
        --with-configdir=/usr/share/alsa
    make -j "$JOBS"
    make DESTDIR="$TARGET" install
)

meson_setup() {
    local build="$1" source="$2"
    shift 2
    if [[ -f "$build/build.ninja" ]]; then
        meson setup --reconfigure "$build" "$source" "$@"
    else
        meson setup "$build" "$source" \
            --cross-file "$OPENWAVE_MESON_TOOLCHAIN" \
            --prefix=/usr --libdir=lib64 "$@"
    fi
}

meson_setup "$OPENWAVE_DEPENDENCY_BUILD/pipewire" "$ROOT/third_party/pipewire" \
    -Ddocs=disabled -Dman=disabled -Dexamples=disabled -Dtests=disabled \
    -Dinstalled_tests=disabled -Dgstreamer=disabled -Dsystemd=disabled \
    -Dlogind=disabled -Dspa-plugins=enabled -Dalsa=enabled -Ddbus=enabled \
    -Dudev=enabled -Dpipewire-alsa=enabled \
    -Dpipewire-jack=disabled -Djack=disabled -Dlibpulse=disabled \
    -Dlibcamera=disabled -Dv4l2=disabled -Dgsettings=disabled \
    -Dreadline=disabled -Dpw-cat=disabled -Dsession-managers=[]
ninja -C "$OPENWAVE_DEPENDENCY_BUILD/pipewire" -j "$JOBS"
DESTDIR="$TARGET" ninja -C "$OPENWAVE_DEPENDENCY_BUILD/pipewire" install

meson_setup "$OPENWAVE_DEPENDENCY_BUILD/wireplumber" "$ROOT/third_party/wireplumber" \
    -Dintrospection=disabled -Ddoc=disabled -Dtests=false \
    -Ddbus-tests=false -Dsystem-lua=false -Dsystemd=disabled \
    -Delogind=disabled -Dmodules=true -Ddaemon=true -Dtools=true
ninja -C "$OPENWAVE_DEPENDENCY_BUILD/wireplumber" -j "$JOBS"
DESTDIR="$TARGET" ninja -C "$OPENWAVE_DEPENDENCY_BUILD/wireplumber" install


bash "$STEPS/kernel.sh"

echo "Audio stack installed into $TARGET; pack OpenWave.img separately."

)

build_audio "$@"
