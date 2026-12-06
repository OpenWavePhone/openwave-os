#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/steps/common.sh"
if (($# != 1)); then echo "Usage: scripts/android-package.sh IMAGES" >&2; exit 2; fi

build_android_package() (
python3 "$ROOT/userspace/waydroid/package/build-package.py" --images "$1"
)

build_android_package "$@"
