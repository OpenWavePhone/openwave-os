#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_qtwayland() (
    source "$ROOT/env.sh" --build
    run_dep qtwayland "$OPENWAVE_SYSROOT/usr/lib64/libQt6WaylandCompositor.so.6" bash "$ROOT/scripts/build-qtwayland-openwave.sh"
)

build_qtwayland "$@"
