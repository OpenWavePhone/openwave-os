#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
source "$STEPS/image-functions.sh"

build_disks() (
    if (($#)); then
        echo "Usage: ninja disks" >&2
        exit 2
    fi
    disks="${OPENWAVE_DISK_DIR:-$ROOT/out/disk}"
    mkdir -p -- "$disks"
    exec 8> "$disks/.build.lock"
    flock -n 8 || { echo "Another disk build is already running." >&2; exit 9; }
    free="$(image_free_gb "$disks")"
    if (( free < ${OPENWAVE_IMAGE_MIN_FREE_GB:-12} )); then
        echo "Only ${free} GiB free in $disks; not building." >&2
        exit 3
    fi

    bash "$STEPS/userspace.sh" 8>&-
    bash "$STEPS/rootfs.sh" 8>&-

    set +u
    source "$ROOT/env.sh" >/dev/null 2>&1 || true
    set -u
    export PATH="${OPENWAVE_SDK:-$ROOT/toolchain}/bin:$PATH:/usr/sbin:/sbin"

    work="$(mktemp -d "$disks/.new.XXXXXX")"
    trap 'rm -rf -- "${work:?}"' EXIT
    cp -a -- "$ROOT/rootfs/." "$work/rootfs"
    OPENWAVE_IMAGE_SIZE="${OPENWAVE_IMAGE_SIZE:-3G}" OPENWAVE_DATA_SIZE="${OPENWAVE_DATA_SIZE:-16G}" \
        OPENWAVE_DATA_IMAGE="$work/userdata.img" build_image "$work/rootfs" "$work/system.img"

    [[ ! -f "$disks/system.img" ]] || mv -f -- "$disks/system.img" "$disks/system.img.previous"
    mv -- "$work/system.img" "$disks/system.img"
    if [[ -f "$disks/userdata.img" ]]; then
        echo "Kept your existing userdata disk."
    else
        mv -- "$work/userdata.img" "$disks/userdata.img"
    fi
    cp -- "$STEPS/disks.md" "$disks/MOUNTING.md"
    echo "System disk:   $disks/system.img"
    echo "Userdata disk: $disks/userdata.img"
)

build_disks "$@"
