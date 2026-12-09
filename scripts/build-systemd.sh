#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$ROOT/env.sh" --build

: "${OPENWAVE_SDK:=$ROOT/toolchain}"
: "${OPENWAVE_TARGET_TRIPLE:=x86_64-unknown-openwave}"
: "${OPENWAVE_SYSROOT:=$OPENWAVE_SDK/sysroot/$OPENWAVE_TARGET_TRIPLE}"
: "${OPENWAVE_MESON_TOOLCHAIN:=$OPENWAVE_SDK/cmake/openwave-${OPENWAVE_TARGET_TRIPLE%%-*}.ini}"
: "${OPENWAVE_DEPENDENCY_BUILD:=$ROOT/out/sdk-dependencies/$OPENWAVE_TARGET_TRIPLE}"
: "${OPENWAVE_BUILD_JOBS:=4}"

SYSROOT="$OPENWAVE_SYSROOT"
WORK="$OPENWAVE_DEPENDENCY_BUILD/systemd-openwave"
STAGE="$WORK/stage"
HOST="${OPENWAVE_TARGET_TRIPLE%%-*}-unknown-linux-gnu"

SYSTEMD_SOURCE="$ROOT/third_party/systemd"
PAM_SOURCE="$ROOT/third_party/linux-pam"
SECCOMP_SOURCE="$ROOT/third_party/libseccomp-2.6.1"
UTIL_LINUX_SOURCE="$ROOT/third_party/util-linux"

export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib64/pkgconfig:$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig"
export PKG_CONFIG_PATH=
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH LIBRARY_PATH

log() { printf '[openwave-systemd] %s\n' "$*"; }
die() { printf '[openwave-systemd] ERROR: %s\n' "$*" >&2; exit 1; }

usage() {
    cat <<'USAGE'
Usage: scripts/build-systemd.sh [deps|systemd|dbus|all|--check]

deps     build libseccomp, the util-linux libraries (libmount, libblkid, libuuid) and Linux-PAM
         into the target sysroot
systemd  configure, build and install systemd into out/sdk-dependencies/<triple>/systemd-openwave/stage
dbus     build dbus-daemon with systemd activation and notification support into out/sdk-dependencies/<triple>/systemd-openwave/dbus-stage\nall      deps, systemd, then dbus (default)
--check  report which pieces are present

Nothing is installed on the host, in rootfs/ or in any image.
USAGE
}

require_tools() {
    local tool
    for tool in meson ninja make pkg-config gperf python3; do
        command -v "$tool" >/dev/null || die "missing host tool: $tool"
    done
    python3 -c 'import jinja2' 2>/dev/null || die 'missing host Python module: jinja2'
    [[ -x "$OPENWAVE_SDK/bin/clang" ]] || die "missing target Clang in $OPENWAVE_SDK/bin"
    [[ -d "$SYSROOT/usr/include" ]] || die "missing target sysroot: $SYSROOT"
    [[ -f "$OPENWAVE_MESON_TOOLCHAIN" ]] || die "missing Meson cross file: $OPENWAVE_MESON_TOOLCHAIN"
}

autotools_environment() {
    export CC="$OPENWAVE_SDK/bin/clang --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$SYSROOT -rtlib=compiler-rt"
    export CXX="$OPENWAVE_SDK/bin/clang++ --target=$OPENWAVE_TARGET_TRIPLE --sysroot=$SYSROOT -rtlib=compiler-rt"
    export AR="$OPENWAVE_SDK/bin/llvm-ar"
    export RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib"
    export NM="$OPENWAVE_SDK/bin/llvm-nm"
    export STRIP="$OPENWAVE_SDK/bin/llvm-strip"
    export CFLAGS='-O2 -fPIC'
    export LDFLAGS='-fuse-ld=lld'
}

build_libseccomp() {
    [[ -f "$SECCOMP_SOURCE/configure" ]] || die "missing $SECCOMP_SOURCE/configure; run python3 scripts/sync-sources.py"
    local build="$WORK/libseccomp"
    mkdir -p "$build"
    (
        autotools_environment
        cd "$build"
        [[ -f Makefile ]] || "$SECCOMP_SOURCE/configure" --host="$HOST" --prefix=/usr --libdir=/usr/lib64 \
            --enable-shared --disable-static --disable-python
        make -j "$OPENWAVE_BUILD_JOBS"
        make DESTDIR="$SYSROOT" install
    )
    pkg-config --exists libseccomp || die 'libseccomp.pc missing after installation'
    log "libseccomp $(pkg-config --modversion libseccomp) ready"
}

build_util_linux_libraries() {
    [[ -f "$UTIL_LINUX_SOURCE/configure" ]] || die "missing $UTIL_LINUX_SOURCE/configure"
    local build="$WORK/util-linux-libraries"
    mkdir -p "$build"
    (
        autotools_environment
        cd "$build"
        [[ -f Makefile ]] || "$UTIL_LINUX_SOURCE/configure" --host="$HOST" --prefix=/usr --libdir=/usr/lib64 \
            --disable-all-programs --disable-nls --disable-static --disable-bash-completion \
            --enable-libmount --enable-libblkid --enable-libuuid \
            --disable-libfdisk --disable-libsmartcols \
            --without-python --without-systemd --without-udev --without-ncurses --without-tinfo \
            --without-readline --without-selinux
        make -j "$OPENWAVE_BUILD_JOBS"
        make DESTDIR="$SYSROOT" install
    )
    pkg-config --exists mount blkid || die 'mount.pc or blkid.pc missing after installation'
    log "libmount $(pkg-config --modversion mount) ready"
}

build_linux_pam() {
    [[ -f "$PAM_SOURCE/meson.build" ]] || die "missing $PAM_SOURCE/meson.build; run python3 scripts/sync-sources.py"
    local build="$WORK/linux-pam"
    local args=(--cross-file "$OPENWAVE_MESON_TOOLCHAIN" --prefix=/usr --libdir=lib64 --sysconfdir=/etc
        --buildtype=release --wrap-mode=nofallback
        -Di18n=disabled -Ddocs=disabled -Daudit=disabled -Deconf=disabled -Dlogind=disabled -Delogind=disabled
        -Dopenssl=disabled -Dselinux=enabled -Dnis=disabled -Dexamples=false -Dpam_userdb=disabled
        -Dsecuredir=/usr/lib64/security -Dsconfigdir=/etc/security -Dvendordir=/usr/share/pam)
    if [[ -f "$build/build.ninja" ]]; then
        meson setup --reconfigure "$build" "$PAM_SOURCE" "${args[@]}"
    else
        meson setup "$build" "$PAM_SOURCE" "${args[@]}"
    fi
    meson compile -C "$build" -j "$OPENWAVE_BUILD_JOBS"
    DESTDIR="$SYSROOT" meson install -C "$build" --no-rebuild
    pkg-config --exists pam || die 'pam.pc missing after installation'
    log "Linux-PAM $(pkg-config --modversion pam) ready"
}

build_deps() {
    require_tools
    mkdir -p "$WORK"
    pkg-config --exists libseccomp && [[ "${OPENWAVE_REBUILD:-}" != *libseccomp* ]] || build_libseccomp
    pkg-config --exists mount blkid && [[ "${OPENWAVE_REBUILD:-}" != *util-linux* ]] || build_util_linux_libraries
    pkg-config --exists pam && [[ "${OPENWAVE_REBUILD:-}" != *pam* ]] || build_linux_pam
}

build_systemd() {
    require_tools
    [[ -f "$SYSTEMD_SOURCE/meson.build" ]] || die "missing $SYSTEMD_SOURCE/meson.build; run python3 scripts/sync-sources.py"
    local package
    for package in libcap libselinux libseccomp mount blkid pam libcrypt libpcre2-8 liblzma libzstd zlib dbus-1; do
        pkg-config --exists "$package" || die "target dependency missing: $package (run scripts/build-systemd.sh deps)"
    done
    local build="$WORK/build"
    local args=(--cross-file "$OPENWAVE_MESON_TOOLCHAIN" --prefix=/usr --libdir=lib64 --sysconfdir=/etc
        --localstatedir=/var --buildtype=release --wrap-mode=nofallback
        -Dmode=release -Dlibc=glibc -Dsplit-bin=false -Dtests=false -Dinstall-tests=false
        -Dman=disabled -Dhtml=disabled -Dtranslations=false
        -Dseccomp=enabled -Dselinux=enabled -Dpam=enabled -Ddbus=enabled -Dlibmount=enabled -Dblkid=enabled
        -Dlibcrypt=enabled -Dpcre2=enabled -Dxz=enabled -Dzstd=enabled -Dzlib=enabled
        -Daudit=disabled -Dacl=disabled -Dkmod=disabled -Dfdisk=disabled -Dpolkit=disabled
        -Dapparmor=disabled -Dsmack=false -Dima=false -Dipe=false
        -Dlz4=disabled -Dbzip2=disabled -Delfutils=disabled -Dopenssl=disabled -Dgcrypt=disabled
        -Dlibcryptsetup=disabled -Dtpm2=disabled -Dglib=disabled -Dlibcurl=disabled -Dlibidn2=disabled
        -Dbpf-framework=disabled -Dbootloader=disabled -Defi=false -Dtpm=false -Dukify=disabled
        -Dkernel-install=false -Dnspawn=disabled -Dmachined=false -Dportabled=false -Dimportd=disabled
        -Dhomed=disabled -Dnetworkd=false -Dresolve=false -Dtimesyncd=false -Dtimedated=false
        -Dlocaled=false -Dfirstboot=false -Dsysupdate=disabled -Drepart=disabled -Dvmspawn=disabled
        -Dxdg-autostart=false -Dbinfmt=false -Dpstore=false -Dvconsole=false -Dbacklight=false
        -Drfkill=false -Dutmp=false -Dldconfig=false -Dhibernate=false -Dsysext=false
        -Dnss-systemd=false -Dnss-myhostname=false -Dnss-resolve=disabled -Dnss-mymachines=disabled
        -Dpamlibdir=/usr/lib64/security -Dpamconfdir=/etc/pam.d
        -Ddbuspolicydir=/usr/share/dbus-1/system.d -Ddbussessionservicedir=/usr/share/dbus-1/services
        -Ddbussystemservicedir=/usr/share/dbus-1/system-services
        -Dlibarchive=disabled -Dxkbcommon=disabled -Dnsresourced=false -Dmountfsd=false -Dstoragetm=false
        -Dsysinstall=false -Dinitrd=false -Dquotacheck=false
        -Dbump-proc-sys-fs-file-max=false -Dbump-proc-sys-fs-nr-open=false
        -Dcoredump=true -Dlogind=true -Dhostnamed=true -Dhwdb=true -Duserdb=true
        -Dsysusers=true -Dtmpfiles=true -Drandomseed=true -Danalyze=true -Doomd=false)
    if [[ -f "$build/build.ninja" ]]; then
        meson setup --reconfigure "$build" "$SYSTEMD_SOURCE" "${args[@]}"
    else
        meson setup "$build" "$SYSTEMD_SOURCE" "${args[@]}"
    fi
    meson compile -C "$build" -j "$OPENWAVE_BUILD_JOBS"
    rm -rf "$STAGE"
    mkdir -p "$STAGE"
    DESTDIR="$STAGE" meson install -C "$build" --no-rebuild
    [[ -x "$STAGE/usr/lib/systemd/systemd" ]] || die 'systemd binary missing from the stage'
    "$OPENWAVE_SDK/bin/llvm-readelf" -h "$STAGE/usr/lib/systemd/systemd" | grep -Fq 'Advanced Micro Devices X86-64' \
        || die 'systemd binary is not an x86_64 target ELF'
    log "systemd staged in $STAGE"
}

build_dbus_daemon() {
    require_tools
    [[ -x "$STAGE/usr/lib/systemd/systemd" ]] || die 'build systemd first (scripts/build-systemd.sh systemd)'
    local source="$ROOT/third_party/dbus-1.16.2" build="$WORK/dbus-build" dstage="$WORK/dbus-stage" pc="$WORK/dbus-pc"
    [[ -f "$source/meson.build" ]] || die "missing $source/meson.build; run python3 scripts/sync-sources.py"
    mkdir -p "$pc"
    printf 'Name: libsystemd\nDescription: systemd client library\nVersion: 262\nLibs: -lsystemd\n' > "$pc/libsystemd.pc"
    local extra="$WORK/dbus-cross.ini"
    printf "[properties]\npkg_config_libdir = ['%s', '%s/usr/lib64/pkgconfig', '%s/usr/lib/pkgconfig', '%s/usr/share/pkgconfig']\n" "$pc" "$SYSROOT" "$SYSROOT" "$SYSROOT" > "$extra"
    local libdir
    libdir="$(dirname "$(find "$STAGE/usr" -name 'libsystemd.so' -o -name 'libsystemd.so.0' | head -n 1)")"
    local args=(--cross-file "$OPENWAVE_MESON_TOOLCHAIN" --cross-file "$extra" --prefix=/usr --libdir=lib64 --sysconfdir=/etc
        --localstatedir=/var --buildtype=release --wrap-mode=nofallback --default-library=shared
        -Dc_args="-I$STAGE/usr/include" -Dc_link_args="-L$libdir -Wl,-rpath-link,$libdir"
        -Dmessage_bus=true -Dtools=true -Dsystemd=enabled
        -Dsystemd_system_unitdir=/usr/lib/systemd/system -Dsystemd_user_unitdir=/usr/lib/systemd/user
        -Dsystem_socket=/run/dbus/system_bus_socket -Ddbus_user=messagebus
        -Dapparmor=disabled -Dselinux=disabled -Dlibaudit=disabled -Dx11_autolaunch=disabled
        -Dmodular_tests=disabled -Dxml_docs=disabled -Ddoxygen_docs=disabled -Dducktype_docs=disabled -Dqt_help=disabled)
    if [[ -f "$build/build.ninja" ]]; then
        meson setup --reconfigure "$build" "$source" "${args[@]}"
    else
        meson setup "$build" "$source" "${args[@]}"
    fi
    meson compile -C "$build" -j "$OPENWAVE_BUILD_JOBS"
    rm -rf "$dstage"
    mkdir -p "$dstage"
    DESTDIR="$dstage" meson install -C "$build" --no-rebuild
    [[ -x "$dstage/usr/bin/dbus-daemon" ]] || die 'dbus-daemon missing from the stage'
    "$OPENWAVE_SDK/bin/llvm-readelf" -d "$dstage/usr/bin/dbus-daemon" | grep -Fq 'libsystemd.so' \
        || die 'dbus-daemon is not linked against libsystemd'
    log "dbus-daemon staged in $dstage"
}

check() {
    local package failed=0
    for package in libseccomp mount blkid pam libselinux libcap; do
        if pkg-config --exists "$package"; then
            printf '%-12s %s\n' "$package" "$(pkg-config --modversion "$package")"
        else
            printf '%-12s MISSING\n' "$package"
            failed=1
        fi
    done
    if [[ -x "$STAGE/usr/lib/systemd/systemd" ]]; then
        printf '%-12s staged\n' systemd
    else
        printf '%-12s not built\n' systemd
        failed=1
    fi
    return "$failed"
}

case "${1:-all}" in
    deps) build_deps ;;
    systemd) build_systemd ;;
    dbus) build_dbus_daemon ;;
    all) build_deps; build_systemd; build_dbus_daemon ;;
    --check) check ;;
    -h|--help) usage ;;
    *) usage >&2; exit 2 ;;
esac
