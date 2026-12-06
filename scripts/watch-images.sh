#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/steps/common.sh"
source "$STEPS/image-functions.sh"

usage() {
    echo "Usage: scripts/watch-images.sh [--interval SECONDS] [--settle SECONDS] [--once]"
}

build_watch() (
    local interval=30 settle=10 once=0
    while (($#)); do
        case "$1" in
            --interval) interval="${2:?--interval needs seconds}"; shift 2 ;;
            --settle) settle="${2:?--settle needs seconds}"; shift 2 ;;
            --once) once=1; shift ;;
            *) usage >&2; exit 2 ;;
        esac
    done
    [[ "$interval" =~ ^[0-9]+$ && "$settle" =~ ^[0-9]+$ ]] || { echo "--interval and --settle take whole seconds" >&2; exit 2; }
    local rootfs="${OPENWAVE_ROOTFS:-$ROOT/rootfs}"
    local images="${OPENWAVE_IMAGE_DIR:-$ROOT/out/images}"
    mkdir -p -- "$images"
    exec 7> "$images/.watch.lock"
    flock -n 7 || { echo "Another image watch is already running." >&2; exit 9; }
    local seen="" current quiet status
    while true; do
        current="$(rootfs_digest "$rootfs")"
        if [[ "$current" != "$seen" ]]; then
            if (( settle > 0 )); then
                while true; do
                    sleep "$settle"
                    quiet="$(rootfs_digest "$rootfs")"
                    [[ "$quiet" == "$current" ]] && break
                    current="$quiet"
                done
            fi
            echo "[$(date '+%F %T')] rootfs $current: building a new image"
            status=0
            (build_image_auto) || status=$?
            if (( status != 0 )); then
                echo "[$(date '+%F %T')] image build did not finish (status $status); will retry when rootfs changes again" >&2
            fi
            seen="$current"
        fi
        if (( once )); then exit "${status:-0}"; fi
        sleep "$interval"
    done
)

build_watch "$@"
