#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_mdns() (

source "$ROOT/env.sh" --build
prepare_llvm
TARGET="$OPENWAVE_SYSROOT"
BUILD="$OPENWAVE_DEPENDENCY_BUILD"
mkdir -p "$BUILD" "$ROOT/third_party"

fetch_source() {
    local package="$1" url="$2" checksum="$3"
    local archive="$BUILD/$package.tar.gz"
    if [[ ! -f "$archive" ]]; then
        curl -L --fail --silent --show-error "$url" -o "$archive"
    fi
    printf '%s  %s\n' "$checksum" "$archive" | sha256sum -c -
    if [[ ! -d "$ROOT/third_party/$package" ]]; then
        tar -xf "$archive" -C "$ROOT/third_party"
    fi
}

fetch_source libdaemon-0.14 \
    https://0pointer.de/lennart/projects/libdaemon/libdaemon-0.14.tar.gz \
    fd23eb5f6f986dcc7e708307355ba3289abe03cc381fc47a80bca4a50aa6b834
fetch_source avahi-0.9-rc5 \
    https://github.com/avahi/avahi/archive/refs/tags/v0.9-rc5.tar.gz \
    5b0a9d88110b0fc8aaafc5cc0a26e83e7d2a4aca3a36bc27c9b626db7ead27b0

AVAHI_SOURCE="$ROOT/third_party/avahi-0.9-rc5"
if [[ ! -f "$AVAHI_SOURCE/configure" ]]; then
    export PATH="$ROOT/out/host-autopoint/usr/bin:$ROOT/out/host-autotools/bin:$PATH"
    if [[ -f "$ROOT/out/host-autopoint/usr/share/gettext/archive.dir.tar.xz" ]]; then
        export gettext_datadir="$ROOT/out/host-autopoint/usr/share/gettext"
    fi
    export ACLOCAL_PATH="/usr/share/aclocal${ACLOCAL_PATH:+:$ACLOCAL_PATH}"
    command -v autoreconf >/dev/null && command -v autopoint >/dev/null || {
        echo 'Avahi source generation requires host autoreconf and autopoint.' >&2
        exit 1
    }
    python3 - "$AVAHI_SOURCE/configure.ac" <<'PY'
from pathlib import Path
import sys
path = Path(sys.argv[1])
source = path.read_text()
source = source.replace(
    'PKG_CHECK_MODULES([PYGOBJECT],[pygobject-3.0],,\n'
    '            [AC_MSG_ERROR(Could not find Python GObject)])',
    'PKG_CHECK_MODULES([PYGOBJECT],[pygobject-3.0])')
path.write_text(source)
PY
    (cd "$AVAHI_SOURCE" && autoreconf -fi)
fi

export CC="$OPENWAVE_SDK/bin/clang --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$TARGET"
export AR="$OPENWAVE_SDK/bin/llvm-ar"
export RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib"
export PKG_CONFIG_LIBDIR="$TARGET/usr/lib64/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$TARGET"

mkdir -p "$BUILD/libdaemon-openwave"
cd "$BUILD/libdaemon-openwave"
"$ROOT/third_party/libdaemon-0.14/configure" \
    --host="$OPENWAVE_AUTOTOOLS_HOST" --prefix=/usr --libdir=/usr/lib64 \
    --disable-lynx --disable-examples
make -j "${OPENWAVE_BUILD_JOBS:-4}"
make DESTDIR="$TARGET" install

mkdir -p "$BUILD/avahi-openwave-0.9"
cd "$BUILD/avahi-openwave-0.9"
export CFLAGS='-O2 -fno-stack-protector'
"$AVAHI_SOURCE/configure" \
    --host="$OPENWAVE_AUTOTOOLS_HOST" --prefix=/usr --libdir=/usr/lib64 \
    --sysconfdir=/etc --localstatedir=/var --runstatedir=/run \
    --with-distro=lfs --with-xml=expat \
    --with-dbus-sys=/usr/share/dbus-1/system.d \
    --with-dbus-system-address=unix:path=/run/dbus/system_bus_socket \
    --with-avahi-priv-access-group=netdev \
    --disable-nls --disable-gtk --disable-gtk3 --disable-qt3 --disable-qt4 \
    --disable-qt5 --disable-gobject --disable-python --disable-pygobject \
    --disable-python-dbus --disable-mono --disable-monodoc \
    --disable-doxygen-doc --disable-manpages --disable-autoipd \
    --disable-compat-libdns_sd --disable-compat-howl --disable-libevent \
    --disable-gdbm --disable-libsystemd --disable-stack-protector
make clean
make -j "${OPENWAVE_BUILD_JOBS:-4}"
make DESTDIR="$TARGET" install

if ! grep -q '^avahi:' "$OPENWAVE_ROOTFS/etc/group"; then
    printf 'avahi:x:84:\n' >> "$OPENWAVE_ROOTFS/etc/group"
fi
if ! grep -q '^avahi:' "$OPENWAVE_ROOTFS/etc/passwd"; then
    printf 'avahi:x:84:84:Avahi mDNS:/run/avahi-daemon:/usr/sbin/nologin\n' \
        >> "$OPENWAVE_ROOTFS/etc/passwd"
fi
rm -f "$TARGET/etc/avahi/services/ssh.service" \
      "$TARGET/etc/avahi/services/sftp-ssh.service"
install -m644 "$ROOT/config/network/avahi-daemon.conf" \
    "$TARGET/etc/avahi/avahi-daemon.conf"

)

build_mdns "$@"
