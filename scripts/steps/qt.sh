#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_qt() (
    source "$ROOT/env.sh" --build
    run_dep qt "$OPENWAVE_SYSROOT/usr/lib64/libQt6Core.so.6" bash -c '
        bash "$1/scripts/build-qt-openwave.sh" fetch && bash "$1/scripts/build-qt-openwave.sh" all' _ "$ROOT"
)

build_qt "$@"
