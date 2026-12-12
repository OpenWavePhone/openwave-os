#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_cross_files() (
    source "$ROOT/env.sh" --bootstrap
    python3 "$ROOT/cross/generate-meson.py" --sdk "$OPENWAVE_SDK" --target "$OPENWAVE_TARGET_TRIPLE"
)

build_cross_files "$@"
