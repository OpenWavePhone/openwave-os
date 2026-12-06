#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/steps/common.sh"
if (($# != 1)); then echo "Usage: scripts/test-selinux.sh NEW_TEST_IMAGE" >&2; exit 2; fi

build_test_selinux() (
    source "$ROOT/env.sh" --build
    python3 "$ROOT/userspace/security/selinux/tests/run-qemu.py" "$1"
)

build_test_selinux "$@"
