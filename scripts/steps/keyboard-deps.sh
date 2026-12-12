#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_keyboard_deps() (
source "$ROOT/env.sh" --build
SOURCE="$ROOT/third_party/qt-everywhere-src-6.10.3/qtvirtualkeyboard"
BUILD="$ROOT/out/keyboard-deps-build"
STAGE="$ROOT/out/keyboard-deps"
if [[ -f "$STAGE/usr/lib64/libQt6VirtualKeyboard.so.6" && "$STAGE/usr/lib64/libQt6VirtualKeyboard.so.6" -nt "$SOURCE/CMakeLists.txt" ]]; then
    exit 0
fi
openwave_cmake_configure -S "$SOURCE" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
    -DQT_HOST_PATH="$OPENWAVE_QT_HOST" \
    -DQT_HOST_PATH_CMAKE_DIR="$OPENWAVE_QT_HOST/lib/cmake" \
    -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
rm -rf "$STAGE"
DESTDIR="$STAGE" cmake --install "$BUILD"
)

build_keyboard_deps "$@"
