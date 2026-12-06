#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_busybox() (
    source "$ROOT/env.sh" --build
    run_dep busybox "$ROOT/out/sdk-dependencies/$OPENWAVE_TARGET_TRIPLE/busybox-openwave/stage/bin/busybox" \
        bash "$ROOT/scripts/build-busybox.sh" build
)

build_busybox "$@"
