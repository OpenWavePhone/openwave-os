#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/steps/common.sh"
source "$STEPS/image-functions.sh"

case $# in
    0) build_image_auto ;;
    2) build_image "$@" ;;
    *) echo "Usage: scripts/make-image.sh [ROOTFS NEW_IMAGE]" >&2; exit 2 ;;
esac
