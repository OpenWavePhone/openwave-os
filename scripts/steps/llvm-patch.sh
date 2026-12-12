#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_llvm_patch() (
    prepare_llvm --source
)

build_llvm_patch "$@"
