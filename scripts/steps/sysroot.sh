#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_sysroot() (
    "$ROOT/scripts/bootstrap-sysroot.sh"
)

if [[ "${OPENWAVE_USE_PREBUILT:-0}" == 1 ]]; then
    exec bash "$STEPS/prebuilt-sdk.sh"
fi
build_sysroot "$@"
