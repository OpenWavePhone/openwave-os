#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_udev() (
    source "$ROOT/env.sh" --build
    run_dep udev "$OPENWAVE_SYSROOT/usr/lib64/libgudev-1.0.so" bash "$ROOT/scripts/build-udev-libraries.sh"
)

build_udev "$@"
