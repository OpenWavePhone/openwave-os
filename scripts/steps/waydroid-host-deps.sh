#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_waydroid_host_deps() (
    source "$ROOT/env.sh" --build
    bash "$ROOT/scripts/build-waydroid-bindings.sh"
    local build="$OPENWAVE_DEPENDENCY_BUILD/waydroid-host"
    local version=7.3.0
    local archive="$build/iproute2-$version.tar.xz"
    local checksum=5c1789d290bba048a6135ed1ab81b0402dd0fb528d1f1421765c42b1fc3d6289
    local source="$build/iproute2-$version"
    local iptables_version=1.8.13
    local iptables_archive="$build/iptables-$iptables_version.tar.xz"
    local iptables_checksum=1afcd33da9e8f913ace6a2126788162e207e26f5d5e29c6573c0e581ffc58b99
    local iptables_source="$build/iptables-$iptables_version"
    local cc
    mkdir -p "$build"

    if [[ ! -f "$archive" ]]; then
        curl -fL --retry 3 \
            "https://www.kernel.org/pub/linux/utils/net/iproute2/iproute2-$version.tar.xz" \
            -o "$archive.partial"
        printf '%s  %s\n' "$checksum" "$archive.partial" | sha256sum -c -
        mv "$archive.partial" "$archive"
    fi
    printf '%s  %s\n' "$checksum" "$archive" | sha256sum -c -
    if [[ ! -d "$source" ]]; then
        mkdir -p "$source"
        tar -xf "$archive" --strip-components=1 -C "$source"
    fi
    printf -v cc '%q --target=%q --sysroot=%q' \
        "$OPENWAVE_SDK/bin/clang" "$OPENWAVE_TARGET_TRIPLE" "$OPENWAVE_SYSROOT"
    rm -f "$source/config.mk"
    (cd "$source" && \
        CC="$cc" AR="$OPENWAVE_SDK/bin/llvm-ar" \
        RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib" \
        PKG_CONFIG=/usr/bin/pkg-config \
        PKG_CONFIG_SYSROOT_DIR="$OPENWAVE_SYSROOT" \
        PKG_CONFIG_LIBDIR="$OPENWAVE_SYSROOT/usr/lib64/pkgconfig:$OPENWAVE_SYSROOT/usr/lib/pkgconfig:$OPENWAVE_SYSROOT/usr/share/pkgconfig" \
        ./configure)
    make -C "$source/lib" CC="$cc" AR="$OPENWAVE_SDK/bin/llvm-ar" \
        RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib" \
        ADDLIB="mpls_ntop.o mpls_pton.o" \
        CFLAGS="--target=$OPENWAVE_TARGET_TRIPLE --sysroot=$OPENWAVE_SYSROOT -O2 -fPIC -I../include -I../include/uapi -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -D_LARGEFILE64_SOURCE -DHAVE_SETNS -DHAVE_HANDLE_AT -DRESOLVE_HOSTNAMES -DLIBDIR=\\\"/usr/lib/iproute2\\\" -DCONF_USR_DIR=\\\"/usr/share/iproute2\\\" -DCONF_ETC_DIR=\\\"/etc/iproute2\\\" -DNETNS_RUN_DIR=\\\"/var/run/netns\\\" -DNETNS_ETC_DIR=\\\"/etc/netns\\\" -DARPDDIR=\\\"/var/lib/arpd\\\" -DCONF_COLOR=COLOR_OPT_NEVER" \
        -j"${OPENWAVE_BUILD_JOBS:-4}"
    make -C "$source/ip" CC="$cc" AR="$OPENWAVE_SDK/bin/llvm-ar" \
        RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib" \
        LIBNETLINK="../lib/libutil.a ../lib/libnetlink.a" \
        LDLIBS="../lib/libutil.a ../lib/libnetlink.a -L$OPENWAVE_SYSROOT/usr/lib64 -lmnl -lselinux -lcap -ldl" \
        CFLAGS="--target=$OPENWAVE_TARGET_TRIPLE --sysroot=$OPENWAVE_SYSROOT -O2 -fPIC -I../include -I../include/uapi -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -D_LARGEFILE64_SOURCE -DHAVE_SETNS -DHAVE_HANDLE_AT -DRESOLVE_HOSTNAMES -DLIBDIR=\\\"/usr/lib/iproute2\\\" -DCONF_USR_DIR=\\\"/usr/share/iproute2\\\" -DCONF_ETC_DIR=\\\"/etc/iproute2\\\" -DNETNS_RUN_DIR=\\\"/var/run/netns\\\" -DNETNS_ETC_DIR=\\\"/etc/netns\\\" -DARPDDIR=\\\"/var/lib/arpd\\\" -DCONF_COLOR=COLOR_OPT_NEVER" \
        -j"${OPENWAVE_BUILD_JOBS:-4}" ip
    install -Dm755 "$source/ip/ip" "$OPENWAVE_RUNTIME_STAGE/sbin/ip"
    install -d "$OPENWAVE_RUNTIME_STAGE/usr/share/iproute2"
    find "$source/etc/iproute2" -maxdepth 1 -type f -exec \
        install -m644 -t "$OPENWAVE_RUNTIME_STAGE/usr/share/iproute2" {} +
    if [[ ! -f "$iptables_archive" ]]; then
        curl -fL --retry 3 \
            "https://www.netfilter.org/pub/iptables/iptables-$iptables_version.tar.xz" \
            -o "$iptables_archive.partial"
        printf '%s  %s\n' "$iptables_checksum" "$iptables_archive.partial" | sha256sum -c -
        mv "$iptables_archive.partial" "$iptables_archive"
    fi
    printf '%s  %s\n' "$iptables_checksum" "$iptables_archive" | sha256sum -c -
    if [[ ! -d "$iptables_source" ]]; then
        mkdir -p "$iptables_source"
        tar -xf "$iptables_archive" --strip-components=1 -C "$iptables_source"
    fi
    if [[ ! -x "$iptables_source/configure" ]]; then
        (cd "$iptables_source" && ./autogen.sh)
    fi
    if [[ ! -f "$iptables_source/Makefile" ]]; then
        (cd "$iptables_source" && \
            CC="$cc" CFLAGS="--target=$OPENWAVE_TARGET_TRIPLE --sysroot=$OPENWAVE_SYSROOT -O2 -fPIC" \
            LDFLAGS="--target=$OPENWAVE_TARGET_TRIPLE --sysroot=$OPENWAVE_SYSROOT -L$OPENWAVE_SYSROOT/usr/lib64" \
            ./configure --host=x86_64-unknown-linux-gnu --prefix=/usr \
                --sbindir=/usr/sbin --libdir=/usr/lib64 \
                --disable-nftables --disable-devel --disable-bpf-compiler)
    fi
    make -C "$iptables_source" CC="$cc" \
        CFLAGS="--target=$OPENWAVE_TARGET_TRIPLE --sysroot=$OPENWAVE_SYSROOT -O2 -fPIC" \
        LDFLAGS="--target=$OPENWAVE_TARGET_TRIPLE --sysroot=$OPENWAVE_SYSROOT -L$OPENWAVE_SYSROOT/usr/lib64" \
        -j"${OPENWAVE_BUILD_JOBS:-4}"
    make -C "$iptables_source" DESTDIR="$OPENWAVE_RUNTIME_STAGE" install
)

build_waydroid_host_deps "$@"
