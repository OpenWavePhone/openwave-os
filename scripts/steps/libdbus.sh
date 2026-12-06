#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_libdbus() (
    source "$ROOT/env.sh" --build
    run_dep libdbus "$OPENWAVE_SYSROOT/usr/lib64/libdbus-1.so" \
        env OPENWAVE_REPO_ROOT="$ROOT" bash "$ROOT/scripts/build-libdbus-openwave.sh"
)

build_libdbus "$@"
