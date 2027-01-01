#!/bin/bash
# llvm.sh patch|build: applies OpenWave's patch to the LLVM source, or compiles the compiler and installs it into the SDK
source "$(dirname "$0")/functions.sh"
step=${1:-}
shift || true

patch_source()
{
    read_options "source patch stamp check-only!" "$@"
    local source=${option[source]} patch=${option[patch]} problem state="already applied"
    [[ -e $source/.git ]] || fail "$source is not a git checkout; run: git submodule update --init llvm-project"
    if ! git -C "$source" apply --reverse --check "$patch" 2> /dev/null; then
        problem=$(git -C "$source" apply --check "$patch" 2>&1) \
            || fail "OpenWave LLVM patch conflicts with $source; nothing was changed"$'\n'"$problem"
        [[ -z ${option[check-only]} ]] \
            || fail "OpenWave LLVM patch is not applied to $source (openwave_llvm_apply_patch is false)"
        git -C "$source" apply --whitespace=nowarn "$patch"
        state=applied
    fi
    sha256_of "$patch" | write_if_changed "${option[stamp]}"
    echo "OpenWave LLVM patch $state"
}

build()
{
    read_options "source build-dir sdk targets? host-cc? host-cxx? jobs? configure-only! stamp? depfile?" "$@"
    local build=${option[build-dir]} sdk=${option[sdk]}
    local log=$build/openwave-gn.log
    # env.sh sets these for the phone's programs. LLVM is for this computer.
    unset CC CXX AR AS LD NM RANLIB STRIP CFLAGS CXXFLAGS CPPFLAGS LDFLAGS CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH \
        CMAKE_TOOLCHAIN_FILE CMAKE_PREFIX_PATH PKG_CONFIG_PATH PKG_CONFIG_SYSROOT_DIR PKG_CONFIG_LIBDIR LLVM
    if [[ ! -f $build/CMakeCache.txt ]]; then
        logged "$log" cmake -S "${option[source]}/llvm" -B "$build" -G Ninja "-DCMAKE_INSTALL_PREFIX=$sdk" \
            -DCMAKE_BUILD_TYPE=Release "-DLLVM_ENABLE_PROJECTS=clang;lld" "-DLLVM_TARGETS_TO_BUILD=${option[targets]:-X86}" \
            -DLLVM_PARALLEL_LINK_JOBS=1 -DLLVM_INCLUDE_TESTS=OFF -DLLVM_BUILD_TESTS=OFF \
            "-DCMAKE_C_COMPILER=${option[host-cc]:-/usr/bin/cc}" "-DCMAKE_CXX_COMPILER=${option[host-cxx]:-/usr/bin/c++}"
    fi
    if [[ -n ${option[configure-only]} ]]; then
        echo "LLVM configured: $build"
        return
    fi
    logged "$log" cmake --build "$build" --parallel "${option[jobs]:-4}"
    logged "$log" cmake --install "$build"
    stat -c '%s %Y' "$sdk/bin/clang" | write_if_changed "${option[stamp]:?}"
    find "${option[source]}" -name .git -prune -o ! -xtype d -print0 | write_depfile "${option[depfile]:?}" "${option[stamp]}"
    echo "LLVM installed: $sdk"
}

case $step in
patch) patch_source "$@" ;;
build) build "$@" ;;
*) fail "Usage: llvm.sh patch|build [OPTIONS]" ;;
esac
