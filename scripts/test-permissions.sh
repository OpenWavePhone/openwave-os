#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/steps/common.sh"
if (($# != 1)); then echo "Usage: scripts/test-permissions.sh NEW_TEST_IMAGE" >&2; exit 2; fi

build_test_permissions() (
    source "$ROOT/env.sh" --build
    python3 "$ROOT/userspace/daemons/permissiond/tests/run-qemu.py" "$1"
)

build_test_permissions "$@"
