#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_bubblewrap() (
source "$ROOT/env.sh" --build
local build="$OPENWAVE_DEPENDENCY_BUILD/bubblewrap" package checksum url archive cc cflags
mkdir -p "$build" "$ROOT/third_party"
for package in libcap-2.78 bubblewrap-0.11.1; do
    case "$package" in
        libcap-2.78)
            checksum=0d621e562fd932ccf67b9660fb018e468a683d7b827541df27813228c996bb11
            url="https://mirrors.edge.kernel.org/pub/linux/libs/security/linux-privs/libcap2/$package.tar.xz" ;;
        bubblewrap-0.11.1)
            checksum=c1b7455a1283b1295879a46d5f001dfd088c0bb0f238abb5e128b3583a246f71
            url="https://github.com/containers/bubblewrap/releases/download/v0.11.1/$package.tar.xz" ;;
    esac
    archive="$ROOT/third_party/$package.tar.xz"
    if [[ ! -f "$archive" ]]; then
        curl -fL --retry 3 "$url" -o "$archive.partial"
        printf '%s  %s\n' "$checksum" "$archive.partial" | sha256sum -c -
        mv "$archive.partial" "$archive"
    fi
    printf '%s  %s\n' "$checksum" "$archive" | sha256sum -c -
    if [[ ! -d "$ROOT/third_party/$package" ]]; then tar -xf "$archive" -C "$ROOT/third_party"; fi
done
local root_label_patch="$ROOT/cross/bubblewrap/root-label.patch"
if ! patch -d "$ROOT/third_party/bubblewrap-0.11.1" -p1 --dry-run -R <"$root_label_patch" >/dev/null 2>&1; then
    patch -d "$ROOT/third_party/bubblewrap-0.11.1" -p1 --forward <"$root_label_patch"
fi
if [[ ! -d "$build/libcap-2.78" ]]; then cp -a "$ROOT/third_party/libcap-2.78" "$build/"; fi
printf -v cc '%q --target=%q --sysroot=%q' "$OPENWAVE_SDK/bin/clang" "$OPENWAVE_TARGET_TRIPLE" "$OPENWAVE_SYSROOT"
cflags='-O2 -fPIC -fstack-protector-strong'
case "$OPENWAVE_TARGET_TRIPLE" in x86_64-*) cflags+=' -mstack-protector-guard=tls' ;; esac
local options=("CC=$cc" "BUILD_CC=${OPENWAVE_HOST_CC:-/usr/bin/cc}"
    "AR=$OPENWAVE_SDK/bin/llvm-ar" "RANLIB=$OPENWAVE_SDK/bin/llvm-ranlib"
    "OBJCOPY=$OPENWAVE_SDK/bin/llvm-objcopy" "CFLAGS=$cflags" BUILD_CFLAGS=-O2
    'LDFLAGS=-Wl,-z,relro,-z,now' GOLANG=no PAM_CAP=no PTHREADS=no USE_GPERF=no
    prefix=/usr lib=lib64 "FAKEROOT=$OPENWAVE_SYSROOT")
make -C "$build/libcap-2.78/libcap" "${options[@]}" -j "${OPENWAVE_BUILD_JOBS:-4}"
make -C "$build/libcap-2.78/libcap" "${options[@]}" install
local configure=()
if [[ -f "$build/bwrap/meson-private/coredata.dat" ]]; then configure+=(--reconfigure); fi
env -u CC -u CXX -u CFLAGS -u CXXFLAGS -u LDFLAGS -u PKG_CONFIG_PATH \
    meson setup "${configure[@]}" "$build/bwrap" "$ROOT/third_party/bubblewrap-0.11.1" \
        --cross-file "$OPENWAVE_MESON_TOOLCHAIN" --prefix=/usr --libdir=lib64 --buildtype=release \
        -Dselinux=enabled -Dtests=false -Dman=disabled -Dbash_completion=disabled -Dzsh_completion=disabled \
        -Dinstall_rpath=/usr/lib64
meson compile -C "$build/bwrap" -j "${OPENWAVE_BUILD_JOBS:-4}"
DESTDIR="$OPENWAVE_SYSROOT" meson install -C "$build/bwrap"
for package in libcap-2.78 bubblewrap-0.11.1; do
    install -Dm644 "$ROOT/third_party/$package/License" "$OPENWAVE_SYSROOT/usr/share/licenses/$package/LICENSE" 2>/dev/null \
        || install -Dm644 "$ROOT/third_party/$package/COPYING" "$OPENWAVE_SYSROOT/usr/share/licenses/$package/LICENSE"
done
)

build_bubblewrap "$@"
