#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_graphics() (
    bash "$ROOT/scripts/build-mesa.sh"
)

build_graphics "$@"
