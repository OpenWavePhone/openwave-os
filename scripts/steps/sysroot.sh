#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_sysroot() (
    "$ROOT/scripts/bootstrap-sysroot.sh"
)

build_sysroot "$@"
