#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_modem() (
source "$ROOT/env.sh" --build
prepare_llvm
local build="$OPENWAVE_DEPENDENCY_BUILD" jobs="${OPENWAVE_BUILD_JOBS:-4}"
mkdir -p "$build" "$ROOT/third_party"
export PKG_CONFIG_SYSROOT_DIR="$OPENWAVE_SYSROOT"
export PKG_CONFIG_LIBDIR="$OPENWAVE_SYSROOT/usr/lib64/pkgconfig:$OPENWAVE_SYSROOT/usr/lib/pkgconfig:$OPENWAVE_SYSROOT/usr/share/pkgconfig"
export PKG_CONFIG_PATH=

modem_dep() {
    local name="$1" version="$2" checksum="$3"; shift 3
    local full="$name-$version"
    local archive="$ROOT/third_party/$full.tar.gz" reconfigure=()
    if [[ ! -f "$archive" ]]; then
        curl -fL --retry 3 --silent --show-error \
            "https://gitlab.freedesktop.org/mobile-broadband/$name/-/archive/$version/$full.tar.gz" -o "$archive.partial"
        mv "$archive.partial" "$archive"
    fi
    printf '%s  %s\n' "$checksum" "$archive" | sha256sum -c - >/dev/null
    if [[ ! -d "$ROOT/third_party/$full" ]]; then tar -xf "$archive" -C "$ROOT/third_party"; fi
    if [[ -f "$build/$full/build.ninja" ]]; then reconfigure=(--reconfigure); fi
    meson setup "${reconfigure[@]}" "$build/$full" "$ROOT/third_party/$full" \
        --cross-file "$OPENWAVE_MESON_TOOLCHAIN" --prefix=/usr --libdir=lib64 --sysconfdir=/etc \
        --localstatedir=/var --buildtype=release "$@"
    ninja -C "$build/$full" -j "$jobs"
    DESTDIR="$OPENWAVE_SYSROOT" meson install -C "$build/$full" --no-rebuild
    for file in "$ROOT/third_party/$full"/COPYING* "$ROOT/third_party/$full"/LICENSES/*; do
        if [[ -f "$file" ]]; then
            install -Dm644 "$file" "$OPENWAVE_SYSROOT/usr/share/licenses/$name/$(basename "$file")"
        fi
    done
}

modem_dep libmbim 1.34.0 55bb88df358f8a36b6e01e63877500d7c6420f5907d2d3101812b4912eabe08f \
    -Dintrospection=false -Dman=false -Dbash_completion=false
modem_dep libqmi 1.38.0 8ee3b3a9002f2b45c825deade85710db006e01674f5f9359d351c192cc926015 \
    -Dintrospection=false -Dman=false -Dbash_completion=false -Dfirmware_update=false \
    -Dmm_runtime_check=false -Dqrtr=false -Dudev=false
modem_dep ModemManager 1.24.2 fbc75adcc0d7b0565f256e7ff4e8872b0a37c4413ff576665f7470932d9c1b68 \
    -Dudevdir=/usr/lib64/udev -Ddbus_policy_dir=/usr/share/dbus-1/system.d -Dsystemdsystemunitdir=no \
    -Dsystemd_suspend_resume=false -Dsystemd_journal=false -Dpolkit=no -Dqrtr=false -Dintrospection=false \
    -Dman=false -Dbash_completion=false -Dexamples=false -Dtests=false
install -Dm644 "$ROOT/config/dbus/org.freedesktop.ModemManager1.conf" \
    "$OPENWAVE_SYSROOT/usr/share/dbus-1/system.d/org.freedesktop.ModemManager1.conf"
rm -f -- "$OPENWAVE_SYSROOT/usr/share/dbus-1/system-services/org.freedesktop.ModemManager1.service"
)

build_modem "$@"
