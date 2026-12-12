#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_llvm() (
    prepare_llvm
    SDK="${OPENWAVE_SDK:-$ROOT/toolchain}"
    BUILD="${OPENWAVE_LLVM_BUILD:-$ROOT/out/llvm-build}"
    configure=(-S "$ROOT/llvm-project/llvm" -B "$BUILD" -G Ninja
               -DCMAKE_INSTALL_PREFIX="$SDK")
    if [[ ! -f "$BUILD/CMakeCache.txt" ]]; then
        configure+=(-DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_PROJECTS='clang;lld'
                    -DLLVM_TARGETS_TO_BUILD="${OPENWAVE_LLVM_TARGETS:-X86}"
                    -DLLVM_PARALLEL_LINK_JOBS=1
                    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_BUILD_TESTS=OFF
                    -DCMAKE_C_COMPILER="${OPENWAVE_HOST_CC:-/usr/bin/cc}"
                    -DCMAKE_CXX_COMPILER="${OPENWAVE_HOST_CXX:-/usr/bin/c++}")
    fi
    native=(env -u CC -u CXX -u AR -u AS -u LD -u NM -u RANLIB -u STRIP
            -u CFLAGS -u CXXFLAGS -u CPPFLAGS -u LDFLAGS -u CPATH
            -u C_INCLUDE_PATH -u CPLUS_INCLUDE_PATH
            -u CMAKE_TOOLCHAIN_FILE -u CMAKE_PREFIX_PATH -u PKG_CONFIG_PATH
            -u PKG_CONFIG_SYSROOT_DIR -u PKG_CONFIG_LIBDIR -u LLVM)
    "${native[@]}" cmake "${configure[@]}"
    "${native[@]}" cmake --build "$BUILD" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
    "${native[@]}" cmake --install "$BUILD"
)

if [[ "${OPENWAVE_USE_PREBUILT:-0}" == 1 ]]; then
    exec bash "$STEPS/prebuilt-sdk.sh"
fi
build_llvm "$@"
