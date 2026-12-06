#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_libmnl() (
    source "$ROOT/env.sh" --build
    run_dep libmnl "$OPENWAVE_SYSROOT/usr/lib64/libmnl.so" bash "$ROOT/scripts/build-network-security-libs.sh"
)

build_libmnl "$@"
