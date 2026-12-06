#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_wpe_qt_adapter() (
    source "$ROOT/env.sh" --build
    run_dep wpe-qt-adapter "$OPENWAVE_SYSROOT/usr/lib64/qt6/qml/org/wpewebkit/qtwpe/libqtwpe.so" \
        bash "$ROOT/scripts/build-wpe-qt-adapter.sh"
)

build_wpe_qt_adapter "$@"
