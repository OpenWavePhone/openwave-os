#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_systemd() (
    source "$ROOT/env.sh" --build
    run_dep systemd "$ROOT/out/sdk-dependencies/$OPENWAVE_TARGET_TRIPLE/systemd-openwave/stage/usr/lib/systemd/systemd" \
        bash "$ROOT/scripts/build-systemd.sh" all
)

build_systemd "$@"
