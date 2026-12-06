#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_packaging() (
source "$ROOT/env.sh" --build
local build="$OPENWAVE_DEPENDENCY_BUILD/packaging" jobs="${OPENWAVE_BUILD_JOBS:-4}"
export LC_ALL=C
local cc cxx
mkdir -p "$build" "$ROOT/third_party"
printf -v cc '%q --target=%q --sysroot=%q' "$OPENWAVE_SDK/bin/clang" "$OPENWAVE_TARGET_TRIPLE" "$OPENWAVE_SYSROOT"

fetch() {
    local name="$1" suffix="$2" url="$3" checksum="$4" directory="${5:-$1}"
    local archive="$ROOT/third_party/$name.$suffix"
    if [[ ! -f "$archive" ]]; then
        curl -fL --retry 3 --silent --show-error "$url" -o "$archive.partial"
        printf '%s  %s\n' "$checksum" "$archive.partial" | sha256sum -c - >/dev/null
        mv "$archive.partial" "$archive"
    fi
    printf '%s  %s\n' "$checksum" "$archive" | sha256sum -c - >/dev/null
    if [[ ! -d "$ROOT/third_party/$directory" ]]; then tar -xf "$archive" -C "$ROOT/third_party"; fi
}
cmake_dep() {
    local name="$1" source="$2"; shift 2
    openwave_cmake_configure -S "$source" -B "$build/$name" -G "${CMAKE_DEP_GENERATOR:-Ninja}" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
        -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib64 -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DCMAKE_INSTALL_RPATH=/usr/lib64 -DBUILD_TESTING=OFF "$@" >"$build/$name.configure.log" 2>&1 \
        || { tail -n 40 "$build/$name.configure.log" >&2; return 1; }
    cmake --build "$build/$name" --parallel "$jobs" >"$build/$name.build.log" 2>&1 \
        || { tail -n 40 "$build/$name.build.log" >&2; return 1; }
    DESTDIR="$OPENWAVE_SYSROOT" cmake --install "$build/$name" >"$build/$name.install.log" 2>&1
    echo "built $name"
}
license() {
    local name="$1" file; shift
    for file in "$@"; do
        if [[ -f "$ROOT/third_party/$name/$file" ]]; then
            install -Dm644 "$ROOT/third_party/$name/$file" "$OPENWAVE_SYSROOT/usr/share/licenses/$name/$(basename "$file")"
        fi
    done
}

fetch zstd-1.5.7 tar.gz https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz \
    eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3
fetch xz-5.8.4 tar.xz https://github.com/tukaani-project/xz/releases/download/v5.8.4/xz-5.8.4.tar.xz \
    4ce24038fd4221e0d13bc1a2de7a4db56e90b92b3bf75321f6c14be73f65de4b
fetch popt-1.19 tar.gz http://ftp.rpm.org/popt/releases/popt-1.x/popt-1.19.tar.gz \
    c25a4838fc8e4c1c8aacb8bd620edb3084a3d63bf8987fdad3ca2758c63240f9
fetch libarchive-3.8.11 tar.xz https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz \
    a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2
fetch lua-5.4.8 tar.gz https://www.lua.org/ftp/lua-5.4.8.tar.gz \
    4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae
fetch file-5.46 tar.gz https://astron.com/pub/file/file-5.46.tar.gz \
    c9cc77c7c560c543135edc555af609d5619dbef011997e988ce40a3d75d86088
fetch rpm-4.19.1.1 tar.bz2 https://ftp.osuosl.org/pub/rpm/releases/rpm-4.19.x/rpm-4.19.1.1.tar.bz2 \
    874091b80efe66f9de8e3242ae2337162e2d7131e3aa4ac99ac22155e9c521e5
fetch libsolv-0.7.41 tar.gz https://github.com/openSUSE/libsolv/archive/refs/tags/0.7.41.tar.gz \
    38b4ee1924f8bd1ec0f6b2ec147e4c54c6deac132db5f90b4214b43ccd32fdd6
fetch curl-8.23.0 tar.xz https://curl.se/download/curl-8.23.0.tar.xz \
    8dadd7d2536a314f982ad05a651b713f426bf7d02cc2c76cffb9796f2218e6c5
fetch fmt-12.2.1 tar.gz https://github.com/fmtlib/fmt/archive/refs/tags/12.2.1.tar.gz \
    449374d74f31b67796dece454d59b93e6f1538efcce0e9ac78000c98142c139e
fetch json-c-json-c-0.19-20260627 tar.gz https://github.com/json-c/json-c/archive/refs/tags/json-c-0.19-20260627.tar.gz \
    f17a6d7d265cf840dfd8f0f46a606d98c6b5b26dc7cfe27275d1546a213086c8
fetch toml11-4.4.0 tar.gz https://github.com/ToruNiina/toml11/archive/refs/tags/v4.4.0.tar.gz \
    815bfe6792aa11a13a133b86e7f0f45edc5d71eb78f5fb6686c49c7f792b9049
fetch librepo-1.20.0 tar.gz https://github.com/rpm-software-management/librepo/archive/refs/tags/1.20.0.tar.gz \
    c21dd3caefe97ea58bc865f92095a9d2db2ec8aab49d0c714d4742094db930b6
fetch dnf5-5.4.8.0 tar.gz https://github.com/rpm-software-management/dnf5/archive/refs/tags/5.4.8.0.tar.gz \
    09f279af798d01073873affb61d7d0ed999f0297e6491b7ffb84c6d755680292
echo "sources verified"

local only="${PACKAGING_ONLY:-}"
step() { [[ -z "$only" || " $only " == *" $1 "* ]]; }

if step zstd; then cmake_dep zstd "$ROOT/third_party/zstd-1.5.7/build/cmake" \
    -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF -DZSTD_BUILD_CONTRIB=OFF \
    -DZSTD_BUILD_STATIC=OFF -DZSTD_BUILD_SHARED=ON -DZSTD_LEGACY_SUPPORT=OFF; license zstd-1.5.7 LICENSE COPYING; fi
if step xz; then cmake_dep xz "$ROOT/third_party/xz-5.8.4" -DBUILD_SHARED_LIBS=ON \
    -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF \
    -DXZ_TOOL_SCRIPTS=OFF -DXZ_NLS=OFF -DXZ_DOXYGEN=OFF; license xz-5.8.4 COPYING; fi
if step popt; then
    mkdir -p "$build/popt" && cd "$build/popt"
    env CC="$cc" AR="$OPENWAVE_SDK/bin/llvm-ar" RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib" CFLAGS='-O2 -fPIC' \
        "$ROOT/third_party/popt-1.19/configure" --host="$OPENWAVE_AUTOTOOLS_HOST" --prefix=/usr --libdir=/usr/lib64 \
        --disable-static --disable-nls >"$build/popt.configure.log" 2>&1
    make -j "$jobs" >"$build/popt.build.log" 2>&1
    make DESTDIR="$OPENWAVE_SYSROOT" install >"$build/popt.install.log" 2>&1
    echo "built popt"; license popt-1.19 COPYING; cd "$ROOT"; fi
if step libarchive; then cmake_dep libarchive "$ROOT/third_party/libarchive-3.8.11" \
    -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF -DENABLE_TEST=OFF \
    -DENABLE_OPENSSL=OFF -DENABLE_BZip2=OFF -DENABLE_LZMA=ON -DENABLE_ZSTD=ON -DENABLE_ZLIB=ON \
    -DENABLE_LZ4=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF \
    -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_ICONV=OFF -DENABLE_LIBB2=OFF -DENABLE_CNG=OFF \
    -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DBUILD_SHARED_LIBS=ON; license libarchive-3.8.11 COPYING; fi
if step lua; then
    local lua="$build/lua-5.4.8"
    rm -rf "$lua"; cp -a "$ROOT/third_party/lua-5.4.8" "$lua"
    make -C "$lua/src" -j "$jobs" liblua.a CC="$cc -std=gnu99" AR="$OPENWAVE_SDK/bin/llvm-ar rcu" \
        RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib" MYCFLAGS='-fPIC -O2' MYLIBS= SYSCFLAGS='-DLUA_USE_POSIX' \
        >"$build/lua.build.log" 2>&1
    install -Dm644 "$lua/src/liblua.a" "$OPENWAVE_SYSROOT/usr/lib64/liblua5.4.a"
    install -dm755 "$OPENWAVE_SYSROOT/usr/include/lua5.4"
    install -m644 "$lua/src/lua.h" "$lua/src/luaconf.h" "$lua/src/lualib.h" "$lua/src/lauxlib.h" "$lua/src/lua.hpp" \
        "$OPENWAVE_SYSROOT/usr/include/lua5.4/"
    install -Dm644 /dev/stdin "$OPENWAVE_SYSROOT/usr/lib64/pkgconfig/lua5.4.pc" <<'LUAPC'
prefix=/usr
libdir=${prefix}/lib64
includedir=${prefix}/include/lua5.4
Name: Lua
Description: Lua 5.4 (static, no dynamic module loading)
Version: 5.4.8
Libs: -L${libdir} -llua5.4 -lm
Cflags: -I${includedir}
LUAPC
    echo "built lua"; license lua-5.4.8 doc/readme.html; fi
if step file; then
    local host="$build/file-host"
    if [[ ! -x "$host/bin/file" ]]; then
        mkdir -p "$host/obj"; (cd "$host/obj" && env -u CC -u CFLAGS "$ROOT/third_party/file-5.46/configure" \
            --prefix="$host" --disable-shared --disable-libseccomp --disable-zlib --disable-bzlib \
            --disable-xzlib --disable-zstdlib --disable-lzlib >"$build/file-host.configure.log" 2>&1 \
            && make -j "$jobs" >"$build/file-host.build.log" 2>&1 && make install >/dev/null 2>&1)
    fi
    mkdir -p "$build/file" && cd "$build/file"
    env CC="$cc" AR="$OPENWAVE_SDK/bin/llvm-ar" RANLIB="$OPENWAVE_SDK/bin/llvm-ranlib" CFLAGS='-O2 -fPIC' \
        "$ROOT/third_party/file-5.46/configure" --host="$OPENWAVE_AUTOTOOLS_HOST" --prefix=/usr --libdir=/usr/lib64 \
        --disable-static --disable-libseccomp --disable-bzlib --disable-xzlib --disable-zstdlib --disable-lzlib \
        >"$build/file.configure.log" 2>&1
    make -j "$jobs" FILE_COMPILE="$host/bin/file" >"$build/file.build.log" 2>&1
    make DESTDIR="$OPENWAVE_SYSROOT" install FILE_COMPILE="$host/bin/file" >"$build/file.install.log" 2>&1
    rm -f "$OPENWAVE_SYSROOT/usr/bin/file"
    echo "built file/libmagic"; license file-5.46 COPYING; cd "$ROOT"; fi
if step rpm; then
    local patch="$ROOT/cross/rpm/cmake-fixes.patch"
    if ! patch -d "$ROOT/third_party/rpm-4.19.1.1" -p1 --dry-run -R <"$patch" >/dev/null 2>&1; then
        patch -d "$ROOT/third_party/rpm-4.19.1.1" -p1 --forward <"$patch" >/dev/null
    fi
    CMAKE_DEP_GENERATOR="Unix Makefiles" cmake_dep rpm "$ROOT/third_party/rpm-4.19.1.1" \
    -DCMAKE_INSTALL_SYSCONFDIR=/etc -DCMAKE_INSTALL_LOCALSTATEDIR=/var \
    -DENABLE_PYTHON=OFF -DENABLE_NLS=OFF -DENABLE_OPENMP=OFF -DENABLE_TESTSUITE=OFF -DENABLE_PLUGINS=ON \
    -DENABLE_CUTF8=OFF -DENABLE_WERROR=OFF -DENABLE_BDB_RO=OFF -DENABLE_NDB=ON -DENABLE_SQLITE=ON \
    -DWITH_INTERNAL_OPENPGP=ON -DWITH_OPENSSL=ON -DWITH_ARCHIVE=ON \
    -DWITH_CAP=ON -DWITH_ACL=OFF -DWITH_SELINUX=ON -DWITH_DBUS=OFF -DWITH_AUDIT=OFF -DWITH_FSVERITY=OFF \
    -DWITH_IMAEVM=OFF -DWITH_FAPOLICYD=OFF -DWITH_READLINE=OFF \
    -DLUA_INCLUDE_DIR="$OPENWAVE_SYSROOT/usr/include/lua5.4" -DLUA_LIBRARY="$OPENWAVE_SYSROOT/usr/lib64/liblua5.4.a"
    license rpm-4.19.1.1 COPYING; fi
if step libsolv; then cmake_dep libsolv "$ROOT/third_party/libsolv-0.7.41" \
    -DENABLE_STATIC=OFF -DDISABLE_SHARED=OFF -DENABLE_RPMDB=ON -DENABLE_RPMDB_LIBRPM=ON -DENABLE_RPMMD=ON \
    -DENABLE_COMPS=ON -DENABLE_COMPLEX_DEPS=ON -DENABLE_ZSTD_COMPRESSION=ON -DENABLE_LZMA_COMPRESSION=ON \
    -DENABLE_BZIP2_COMPRESSION=OFF -DENABLE_ZCHUNK_COMPRESSION=OFF -DENABLE_HELIXREPO=OFF -DENABLE_SUSEREPO=OFF \
    -DENABLE_DEBIAN=OFF -DENABLE_ARCHREPO=OFF -DENABLE_CUDFREPO=OFF -DENABLE_APPDATA=OFF -DENABLE_PYTHON=OFF \
    -DENABLE_PERL=OFF -DENABLE_RUBY=OFF -DENABLE_TCL=OFF -DWITH_LIBXML2=ON -DWITHOUT_COOKIEOPEN=OFF \
    -DUSE_VENDORDIRS=OFF -DMULTI_SEMANTICS=OFF -DFEDORA=ON -DENABLE_CONDA=OFF; license libsolv-0.7.41 LICENSE.BSD; fi
if step curl; then cmake_dep curl "$ROOT/third_party/curl-8.23.0" -DBUILD_SHARED_LIBS=ON -DBUILD_STATIC_LIBS=OFF \
    -DBUILD_CURL_EXE=OFF -DCURL_USE_OPENSSL=ON -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DCURL_USE_LIBSSH=OFF \
    -DUSE_NGHTTP2=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DCURL_ZLIB=ON -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON \
     -DCURL_DISABLE_TFTP=ON -DCURL_DISABLE_TELNET=ON -DCURL_DISABLE_DICT=ON -DCURL_DISABLE_GOPHER=ON \
    -DCURL_DISABLE_IMAP=ON -DCURL_DISABLE_POP3=ON -DCURL_DISABLE_SMTP=ON -DCURL_DISABLE_RTSP=ON -DCURL_DISABLE_MQTT=ON \
    -DCURL_DISABLE_SMB=ON -DENABLE_CURL_MANUAL=OFF -DENABLE_UNIX_SOCKETS=ON -DCURL_CA_BUNDLE=/etc/ssl/cert.pem; \
    license curl-8.23.0 COPYING; fi
if step fmt; then cmake_dep fmt "$ROOT/third_party/fmt-12.2.1" -DBUILD_SHARED_LIBS=ON -DFMT_TEST=OFF -DFMT_DOC=OFF \
    -DFMT_INSTALL=ON; license fmt-12.2.1 LICENSE; fi
if step json-c; then cmake_dep json-c "$ROOT/third_party/json-c-json-c-0.19-20260627" -DBUILD_SHARED_LIBS=ON \
    -DBUILD_STATIC_LIBS=OFF -DBUILD_APPS=OFF -DDISABLE_WERROR=ON; license json-c-json-c-0.19-20260627 COPYING; fi
if step toml11; then cmake_dep toml11 "$ROOT/third_party/toml11-4.4.0" -Dtoml11_BUILD_TEST=OFF; license toml11-4.4.0 LICENSE; fi
if step librepo; then
    cmake_dep librepo "$ROOT/third_party/librepo-1.20.0" -DUSE_GPGME=OFF -DWITH_ZCHUNK=OFF \
    -DCURL_LIBRARY="$OPENWAVE_SYSROOT/usr/lib64/libcurl.so" -DCURL_INCLUDE_DIR="$OPENWAVE_SYSROOT/usr/include" \
    -DCMAKE_SHARED_LINKER_FLAGS=-Wl,--no-undefined \
    -DENABLE_TESTS=OFF -DENABLE_DOCS=OFF -DENABLE_EXAMPLES=OFF -DENABLE_PYTHON=OFF -DENABLE_SELINUX=OFF; \
    license librepo-1.20.0 COPYING; fi
if step libdnf5; then
    local patch="$ROOT/cross/libdnf5/libcxx-compat.patch"
    if ! patch -d "$ROOT/third_party/dnf5-5.4.8.0" -p1 --dry-run -R <"$patch" >/dev/null 2>&1; then
        patch -d "$ROOT/third_party/dnf5-5.4.8.0" -p1 --forward <"$patch" >/dev/null
    fi
    cmake_dep libdnf5 "$ROOT/third_party/dnf5-5.4.8.0" --compile-no-warning-as-error \
    -DWITH_DNF5=OFF -DWITH_DNF5DAEMON_CLIENT=OFF -DWITH_DNF5DAEMON_SERVER=OFF -DWITH_LIBDNF5_CLI=OFF \
    -DWITH_DNF5_PLUGINS=OFF -DWITH_PLUGIN_ACTIONS=OFF -DWITH_PLUGIN_APPSTREAM=OFF -DWITH_PLUGIN_EXPIRED_PGP_KEYS=OFF \
    -DWITH_PLUGIN_MANIFEST=OFF -DWITH_PLUGIN_LOCAL=OFF -DWITH_PLUGIN_SYSTEMD_INHIBIT=OFF -DWITH_PYTHON_PLUGINS_LOADER=OFF \
    -DWITH_DNF5_OBSOLETES_DNF=OFF -DWITH_ACL=OFF -DWITH_COMPS=ON -DWITH_MODULEMD=OFF -DWITH_SYSTEMD=OFF \
    -DWITH_HTML=OFF -DWITH_MAN=OFF -DWITH_TRANSLATIONS=OFF -DWITH_TESTS=OFF -DWITH_PERL5=OFF -DWITH_PYTHON3=OFF \
    -DWITH_RUBY=OFF -DWITH_GO=OFF -DWITH_SANITIZERS=OFF; license dnf5-5.4.8.0 COPYING.md; fi
echo "packaging stack built into $OPENWAVE_SYSROOT"
)

build_packaging "$@"
