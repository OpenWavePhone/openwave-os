#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_sdk() (
source "$ROOT/env.sh" --build
prepare_llvm
BUILD="$ROOT/out/sdk-$OPENWAVE_TARGET_TRIPLE"
progress_plan_ninja userspace/sdk "$BUILD"
progress_part userspace/sdk
openwave_cmake_configure -S "$ROOT/userspace/sdk" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
    -DCMAKE_INSTALL_PREFIX="$OPENWAVE_SDK"
cmake --build "$BUILD" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
cmake --install "$BUILD"
if [[ -d "$ROOT/out/os-sdk/sysroot" && "$OPENWAVE_SDK" == "$ROOT/out/os-sdk" ]]; then
    python3 "$ROOT/scripts/sync-sdk-sysroot.py" --target "$OPENWAVE_TARGET_TRIPLE"
fi
)

build_sdk "$@"
