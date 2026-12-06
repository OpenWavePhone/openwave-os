#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_waydroid_bindings() (
    bash "$ROOT/scripts/build-waydroid-bindings.sh"
)

build_waydroid_bindings "$@"
