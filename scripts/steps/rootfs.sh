#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_rootfs() (
    if (($#)); then
        echo "Usage: ninja rootfs" >&2
        exit 2
    fi
    source "$ROOT/env.sh" --build
    python3 "$ROOT/scripts/assemble-openwave-rootfs.py"
)

build_rootfs "$@"
