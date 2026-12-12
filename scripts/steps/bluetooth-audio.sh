#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_bluetooth_audio() (

source "$ROOT/env.sh" --build
prepare_llvm
TOOLCHAIN="$OPENWAVE_SDK/bin"
SYSROOT="$OPENWAVE_SYSROOT"
ELL_SOURCE="$ROOT/third_party/ell"
SBC_SOURCE="$ROOT/third_party/sbc-2.2"
BLUEZ_SOURCE="$ROOT/third_party/bluez"
PIPEWIRE_SOURCE="$ROOT/third_party/pipewire"

for source in "$ELL_SOURCE/configure" "$SBC_SOURCE/configure" "$BLUEZ_SOURCE/configure" "$PIPEWIRE_SOURCE/meson.build"; do
    if [[ ! -f "$source" ]]; then
        echo "Missing source: $source" >&2
        exit 1
    fi
done

for patch in \
    "$ROOT/patches/pipewire/pipewire-1.4.9-clang-const.patch" \
    "$ROOT/patches/pipewire/pipewire-1.4.9-bluez5-clang-const.patch" \
    "$ROOT/patches/pipewire/pipewire-1.4.9-bluez5-release.patch" \
    "$ROOT/patches/pipewire/pipewire-1.4.9-openwave-app-access.patch"; do
    if ! git -C "$PIPEWIRE_SOURCE" apply --reverse --check "$patch" 2>/dev/null; then
        git -C "$PIPEWIRE_SOURCE" apply --check "$patch"
        git -C "$PIPEWIRE_SOURCE" apply "$patch"
    fi
done

export CC="$TOOLCHAIN/clang --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$SYSROOT"
export AR="$TOOLCHAIN/llvm-ar"
export RANLIB="$TOOLCHAIN/llvm-ranlib"
export STRIP="$TOOLCHAIN/llvm-strip"
export PKG_CONFIG_PATH=""
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib64/pkgconfig:$SYSROOT/usr/share/pkgconfig"

mkdir -p "$OPENWAVE_DEPENDENCY_BUILD/ell-openwave" "$OPENWAVE_DEPENDENCY_BUILD/sbc-openwave" "$OPENWAVE_DEPENDENCY_BUILD/bluez-openwave"
(
    cd "$OPENWAVE_DEPENDENCY_BUILD/sbc-openwave"
    "$SBC_SOURCE/configure" --host="$OPENWAVE_AUTOTOOLS_HOST" \
        --build=x86_64-pc-linux-gnu --prefix=/usr --libdir=/usr/lib64 \
        --disable-tools --disable-tester --disable-static
    make -j "${OPENWAVE_BUILD_JOBS:-4}"
    make DESTDIR="$SYSROOT" install
)
(
    cd "$OPENWAVE_DEPENDENCY_BUILD/ell-openwave"
    "$ELL_SOURCE/configure" --host="$OPENWAVE_AUTOTOOLS_HOST" \
        --build=x86_64-pc-linux-gnu --prefix=/usr --libdir=/usr/lib64 \
        --disable-static --disable-tests --disable-tools --disable-examples
    make -j "${OPENWAVE_BUILD_JOBS:-4}"
    make DESTDIR="$SYSROOT" install
)
(
    cd "$OPENWAVE_DEPENDENCY_BUILD/bluez-openwave"
    "$BLUEZ_SOURCE/configure" --host="$OPENWAVE_AUTOTOOLS_HOST" \
        --build=x86_64-pc-linux-gnu --prefix=/usr --libdir=/usr/lib64 \
        --sysconfdir=/etc --localstatedir=/var --disable-cups --disable-midi \
        --disable-obex --disable-client --disable-tools --disable-monitor \
        --disable-systemd --disable-manpages --enable-external-ell \
        --enable-library --with-dbusconfdir=/usr/share \
        --with-dbussystembusdir=/usr/share/dbus-1/system-services \
        --with-dbussessionbusdir=/usr/share/dbus-1/services \
        --with-udevdir=/usr/lib64/udev
    make -j "${OPENWAVE_BUILD_JOBS:-4}"
    make DESTDIR="$SYSROOT" install
)

if [[ -x "$ROOT/out/host-tools/bin/gdbus-codegen" ]]; then
    export PATH="$ROOT/out/host-tools/bin:$PATH"
fi

pipewire_build="$OPENWAVE_DEPENDENCY_BUILD/pipewire"
if [[ -f "$pipewire_build/build.ninja" ]] &&
   ! grep -Fqx "cross_file = ['$OPENWAVE_MESON_TOOLCHAIN']" "$pipewire_build/meson-private/cmd_line.txt"; then
    sdk_key=$(printf '%s' "$OPENWAVE_MESON_TOOLCHAIN" | sha256sum | cut -c1-16)
    pipewire_build="$OPENWAVE_DEPENDENCY_BUILD/pipewire-$sdk_key"
fi

pipewire_options=(
    -Dbluez5=enabled -Dlibusb=disabled
    -Dbluez5-backend-hfp-native=disabled -Dbluez5-backend-hsp-native=disabled
    -Dbluez5-backend-ofono=disabled -Dbluez5-backend-hsphfpd=disabled
    -Dbluez5-codec-aac=disabled -Dbluez5-codec-aptx=disabled
    -Dbluez5-codec-ldac=disabled -Dbluez5-codec-lc3=disabled
    -Dbluez5-codec-lc3plus=disabled -Dbluez5-codec-opus=disabled
    -Dbluez5-codec-g722=disabled
)
if [[ -f "$pipewire_build/build.ninja" ]]; then
    meson configure "$pipewire_build" "${pipewire_options[@]}"
else
    meson setup "$pipewire_build" "$PIPEWIRE_SOURCE" \
        --cross-file="$OPENWAVE_MESON_TOOLCHAIN" \
        --prefix=/usr --libdir=lib64 \
        -Ddocs=disabled -Dman=disabled -Dexamples=disabled -Dtests=disabled \
        -Dinstalled_tests=disabled -Dgstreamer=disabled -Dsystemd=disabled \
        -Dlogind=disabled -Dspa-plugins=enabled -Dalsa=enabled -Ddbus=enabled \
        -Dudev=enabled -Dpipewire-alsa=enabled -Dpipewire-jack=disabled \
        -Djack=disabled -Dlibpulse=disabled -Dlibcamera=disabled \
        -Dv4l2=disabled -Dgsettings=disabled -Dreadline=disabled \
        -Dpw-cat=disabled '-Dsession-managers=[]' "${pipewire_options[@]}"
fi

if ! command -v gdbus-codegen >/dev/null 2>&1; then
    echo "The host gdbus-codegen build tool is required" >&2
    exit 1
fi
meson compile -C "$pipewire_build" -j "${OPENWAVE_BUILD_JOBS:-4}"
DESTDIR="$SYSROOT" meson install -C "$pipewire_build"
install -Dm644 "$ROOT/config/audio/10-openwave-wireplumber.conf" \
    "$SYSROOT/etc/wireplumber/wireplumber.conf.d/10-openwave-wireplumber.conf"
echo "Installed target BlueZ library, SBC, PipeWire BlueZ SPA and WirePlumber configuration."

)

build_bluetooth_audio "$@"
