#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_userspace() (

source "$ROOT/env.sh" --build
BUILD="$ROOT/out/userspace-$OPENWAVE_TARGET_TRIPLE"
MPG123_BUILD="$OPENWAVE_DEPENDENCY_BUILD/mpg123"
if (($#)); then
    echo "Usage: ninja userspace" >&2
    exit 2
fi

progress_plan_ninja third_party/mpg123 "$MPG123_BUILD"
progress_plan_ninja userspace/sdk "$ROOT/out/sdk-$OPENWAVE_TARGET_TRIPLE"
progress_plan_ninja userspace "$BUILD"
progress_plan_make userspace/daemons -C "$ROOT/userspace/daemons"

progress_part userspace/waydroid
bash "$STEPS/waydroid-host-deps.sh"

prepare_llvm

fetch_tar libzip-1.12.1 https://github.com/nih-at/libzip/releases/download/v1.12.1/libzip-1.12.1.tar.xz \
    c40062022a1963c80573d48f6070792297cecd7c6bffe3aefcac0d8b9bee8913

progress_part third_party/mpg123
openwave_cmake_configure -S "$ROOT/third_party/mpg123-1.33.7/ports/cmake" -B "$MPG123_BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_INSTALL_LIBDIR=lib64 \
    -DBUILD_SHARED_LIBS=ON \
    -DBUILD_LIBOUT123=OFF \
    -DBUILD_PROGRAMS=OFF \
    -DNETWORK=OFF \
    -DNO_LAYER1=ON \
    -DNO_LAYER2=ON
cmake --build "$MPG123_BUILD" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
DESTDIR="$OPENWAVE_SYSROOT" cmake --install "$MPG123_BUILD"

bash "$STEPS/sdk.sh"
if [[ ! -x "$OPENWAVE_SYSROOT/usr/bin/bwrap" ]]; then bash "$STEPS/bubblewrap.sh"; fi

progress_part userspace
openwave_cmake_configure -S "$ROOT/userspace" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" \
    -DQT_HOST_PATH="$OPENWAVE_QT_HOST" \
    -DQT_HOST_PATH_CMAKE_DIR="$OPENWAVE_QT_HOST/lib/cmake" \
    -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
DESTDIR="$OPENWAVE_RUNTIME_STAGE" cmake --install "$BUILD"
progress_part userspace/daemons
make -C "$ROOT/userspace/daemons" -j"${OPENWAVE_BUILD_JOBS:-4}"
make -C "$ROOT/userspace/daemons" install DESTDIR="$OPENWAVE_RUNTIME_STAGE"
progress_part userspace/rpms
python3 "$ROOT/scripts/build-rpms.py"

if [[ -f "$ROOT/Marisa Stole Her Precious Thing.mp3" ]]; then
    install -d -m755 "$OPENWAVE_RUNTIME_STAGE/Data/Users/root/Musics"
    install -m644 "$ROOT/Marisa Stole Her Precious Thing.mp3" \
        "$OPENWAVE_RUNTIME_STAGE/Data/Users/root/Musics/Marisa Stole her Precious Thing.mp3"
fi

progress_part tzdata
bash "$STEPS/tzdata.sh"

)

build_userspace "$@"
