build_image() (
RUNTIME_INPUT="${1:?Usage: scripts/make-image.sh ROOTFS NEW_IMAGE}"
while [[ "$RUNTIME_INPUT" != / && "$RUNTIME_INPUT" == */ ]]; do
    RUNTIME_INPUT="${RUNTIME_INPUT%/}"
done
if [[ -L "$RUNTIME_INPUT" ]]; then
    echo "Refusing symlinked runtime root: $RUNTIME_INPUT" >&2
    exit 1
fi
RUNTIME="$(realpath -- "$RUNTIME_INPUT")"
IMAGE="${2:?Specify a new image path}"
[[ -f "$RUNTIME/init" && -f "$RUNTIME/System/Applications/com.openwave.shell/bin/ocean-launcher" ]]
if [[ -e "$IMAGE" || -L "$IMAGE" ]]; then
    echo "Refusing to overwrite existing image: $IMAGE" >&2
    exit 1
fi
python3 "$ROOT/scripts/prepare-openwave-boot.py" --rootfs "$RUNTIME" \
    --sdk "${OPENWAVE_SDK:-$ROOT/toolchain}" \
    --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}"
OPENWAVE_OPENRC_ROOT="$RUNTIME" python3 "$ROOT/userspace/openrc/validate_openrc.py"
mkdir -p -- "$(dirname -- "$IMAGE")"
TEMP_IMAGE="$(mktemp "${IMAGE}.tmp.XXXXXX")"
LABELED_IMAGE="${TEMP_IMAGE}.labeled"
trap 'rm -f -- "$TEMP_IMAGE" "$LABELED_IMAGE"' EXIT
truncate -s "${OPENWAVE_IMAGE_SIZE:-2G}" "$TEMP_IMAGE"
OPENWAVE_IMAGE_BUILDER_UID="$(id -u)" OPENWAVE_IMAGE_BUILDER_GID="$(id -g)" fakeroot -- bash -Eeuo pipefail -c '
    python3 "$3" "$1"
    if [[ -x "$1/usr/libexec/dbus-daemon-launch-helper" ]]; then
        messagebus_gid="$(awk -F: '\''$1 == "messagebus" { print $3; exit }'\'' "$1/etc/group")"
        [[ "$messagebus_gid" =~ ^[0-9]+$ ]]
        chown 0:"$messagebus_gid" "$1/usr/libexec/dbus-daemon-launch-helper"
        chmod 4750 "$1/usr/libexec/dbus-daemon-launch-helper"
    fi
    mke2fs -q -t ext4 -L OpenWave -d "$1" "$2"
' _ "$RUNTIME" "$TEMP_IMAGE" "$ROOT/scripts/image-owners.py"
debugfs -w -R 'sif <2> mode 040755' "$TEMP_IMAGE" >/dev/null
e2fsck -fn "$TEMP_IMAGE"
python3 "$ROOT/scripts/build-openwave-selinux.py" --verify-only \
    --sdk "${OPENWAVE_SDK:-$ROOT/toolchain}" \
    --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}" --stage "$RUNTIME"
python3 "$ROOT/scripts/openwave-label-ext4.py" --rootfs "$RUNTIME" \
    --image "$TEMP_IMAGE" --output "$LABELED_IMAGE"
python3 "$ROOT/scripts/build-openwave-selinux.py" --verify-only \
    --sdk "${OPENWAVE_SDK:-$ROOT/toolchain}" \
    --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}" --stage "$RUNTIME"
[[ -s "$LABELED_IMAGE" ]] || { echo "ERROR: the labeled image was not produced; no image written" >&2; exit 1; }
ln -- "$LABELED_IMAGE" "$IMAGE"
mv -- "${LABELED_IMAGE}.label.log" "${IMAGE}.label.log"
echo "Created runtime image: $IMAGE"
)

rootfs_digest() {
    local root="${1:?rootfs path}"
    (cd -- "$root" && find . -xdev -printf '%p\t%y\t%s\t%T@\t%m\n' | LC_ALL=C sort | sha256sum | cut -c1-16)
}

image_free_gb() {
    local dir="${1:?directory}"
    df -P --block-size=1G -- "$dir" | awk 'NR == 2 { print $4 }'
}

build_image_auto() (
    set +u
    source "$ROOT/env.sh" >/dev/null 2>&1 || true
    set -u
    export PATH="${OPENWAVE_SDK:-$ROOT/toolchain}/bin:$PATH:/usr/sbin:/sbin"
    local rootfs="${OPENWAVE_ROOTFS:-$ROOT/rootfs}"
    local images="${OPENWAVE_IMAGE_DIR:-$ROOT/out/images}"
    local min_free="${OPENWAVE_IMAGE_MIN_FREE_GB:-12}"
    [[ -d "$rootfs" && ! -L "$rootfs" ]] || { echo "No rootfs directory: $rootfs (run ninja rootfs)" >&2; exit 1; }
    mkdir -p -- "$images"
    exec 8> "$images/.build.lock"
    flock -n 8 || { echo "Another image build is already running." >&2; exit 9; }
    local digest existing attempt
    digest="$(rootfs_digest "$rootfs")"
    existing="$(compgen -G "$images/OpenWave-*-$digest.img" | sort | tail -n 1 || true)"
    if [[ -n "$existing" ]]; then
        ln -sfn -- "$(basename -- "$existing")" "$images/OpenWave-latest.img"
        echo "rootfs is unchanged since $existing"
        exit 0
    fi
    local free
    free="$(image_free_gb "$images")"
    if (( free < min_free )); then
        echo "Only ${free} GiB free in $images (need $min_free GiB); not building. Free space or set OPENWAVE_IMAGE_MIN_FREE_GB." >&2
        exit 3
    fi
    local snapshot
    snapshot="$(mktemp -d "$images/.snapshot.XXXXXX")"
    trap 'rm -rf -- "$snapshot"' EXIT
    for attempt in 1 2 3; do
        cp -a -- "$rootfs/." "$snapshot/"
        if [[ "$(rootfs_digest "$rootfs")" == "$digest" ]]; then break; fi
        echo "rootfs changed while it was being copied; copying again ($attempt)"
        rm -rf -- "$snapshot"
        snapshot="$(mktemp -d "$images/.snapshot.XXXXXX")"
        digest="$(rootfs_digest "$rootfs")"
        if (( attempt == 3 )); then echo "rootfs keeps changing; try again later" >&2; exit 4; fi
    done
    existing="$(compgen -G "$images/OpenWave-*-$digest.img" | sort | tail -n 1 || true)"
    if [[ -n "$existing" ]]; then
        ln -sfn -- "$(basename -- "$existing")" "$images/OpenWave-latest.img"
        echo "rootfs is unchanged since $existing"
        exit 0
    fi
    local image
    image="$images/OpenWave-$(date -u +%Y%m%d-%H%M%S)-$digest.img"
    OPENWAVE_IMAGE_SIZE="${OPENWAVE_IMAGE_SIZE:-8G}" build_image "$snapshot" "$image" || { echo "Image build failed; nothing was published." >&2; exit 5; }
    [[ -s "$image" ]] || { echo "Image build reported success but $image does not exist." >&2; exit 6; }
    ln -sfn -- "$(basename -- "$image")" "$images/OpenWave-latest.img"
    printf '%s\n' "$digest" > "$image.rootfs-digest"
    echo "New image for rootfs $digest: $image"
    echo "Boot it with: ./run-openwave --image $image run"
)
