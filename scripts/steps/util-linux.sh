#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_util_linux() (
    source "$ROOT/env.sh" --build
    run_dep util-linux "$ROOT/out/sdk-dependencies/$OPENWAVE_TARGET_TRIPLE/util-linux-openwave/stage" \
        env OPENWAVE_REPO_ROOT="$ROOT" bash "$ROOT/scripts/build-util-linux-openwave.sh" build
)

build_util_linux "$@"
