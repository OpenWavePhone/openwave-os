# Turn a prepared runtime tree into a read-only system image and a persistent
# userdata image. Neither path may exist. Does not run the boot preparation.
make_split_images() (
RUNTIME="${1:?runtime tree}"
IMAGE="${2:?system image path}"
DATA_IMAGE="${3:?userdata image path}"
for existing in "$IMAGE" "$DATA_IMAGE"; do
    if [[ -e "$existing" || -L "$existing" ]]; then
        echo "Refusing to overwrite existing image: $existing" >&2
        exit 1
    fi
done
[[ "$IMAGE" != "$DATA_IMAGE" ]] || { echo "System and userdata images need different paths" >&2; exit 1; }
mkdir -p -- "$(dirname -- "$IMAGE")" "$(dirname -- "$DATA_IMAGE")"
TREES="$(mktemp -d "${IMAGE}.trees.XXXXXX")"
TEMP_IMAGE="$(mktemp "${IMAGE}.tmp.XXXXXX")"
TEMP_DATA="$(mktemp "${DATA_IMAGE}.tmp.XXXXXX")"
LABELED_IMAGE="${TEMP_IMAGE}.labeled"
LABELED_DATA="${TEMP_DATA}.labeled"
trap 'rm -rf -- "$TREES" "$TEMP_IMAGE" "$LABELED_IMAGE" "$TEMP_DATA" "$LABELED_DATA"' EXIT
python3 "$ROOT/scripts/split-rootfs.py" "$RUNTIME" "$TREES/system" "$TREES/data"
truncate -s "${OPENWAVE_IMAGE_SIZE:-2G}" "$TEMP_IMAGE"
truncate -s "${OPENWAVE_DATA_SIZE:-16G}" "$TEMP_DATA"
OPENWAVE_IMAGE_BUILDER_UID="$(id -u)" OPENWAVE_IMAGE_BUILDER_GID="$(id -g)" fakeroot -- bash -Eeuo pipefail -c '
    python3 "$5" "$1" --data-tree "$3" --accounts "$3/SystemData/var/lib/openwave-accounts/passwd"
    if [[ -x "$1/usr/libexec/dbus-daemon-launch-helper" ]]; then
        messagebus_gid="$(awk -F: '\''$1 == "messagebus" { print $3; exit }'\'' "$1/etc/group")"
        [[ "$messagebus_gid" =~ ^[0-9]+$ ]]
        chown 0:"$messagebus_gid" "$1/usr/libexec/dbus-daemon-launch-helper"
        chmod 4750 "$1/usr/libexec/dbus-daemon-launch-helper"
    fi
    mke2fs -q -t ext4 -L OpenWave -d "$1" "$2"
    mke2fs -q -t ext4 -m 1 -L OpenWaveData -d "$3" "$4"
' _ "$TREES/system" "$TEMP_IMAGE" "$TREES/data" "$TEMP_DATA" "$ROOT/scripts/image-owners.py"
debugfs -w -R 'sif <2> mode 040755' "$TEMP_IMAGE" >/dev/null
debugfs -w -R 'sif <2> mode 040755' "$TEMP_DATA" >/dev/null
e2fsck -fn "$TEMP_IMAGE"
e2fsck -fn "$TEMP_DATA"
python3 "$ROOT/scripts/openwave-label-ext4.py" --rootfs "$TREES/system" \
    --image "$TEMP_IMAGE" --output "$LABELED_IMAGE"
python3 "$ROOT/scripts/openwave-label-ext4.py" --rootfs "$TREES/data" \
    --image "$TEMP_DATA" --output "$LABELED_DATA" --contexts-root "$TREES/system" \
    --guest-prefix /Data --alias /Applications=/Applications \
    --alias /SystemData/var=/var --alias /SystemData/opt=/opt
[[ -s "$LABELED_IMAGE" && -s "$LABELED_DATA" ]] || { echo "ERROR: a labeled image was not produced; no image written" >&2; exit 1; }
ln -- "$LABELED_IMAGE" "$IMAGE"
ln -- "$LABELED_DATA" "$DATA_IMAGE"
mv -- "${LABELED_IMAGE}.label.log" "${IMAGE}.label.log"
mv -- "${LABELED_DATA}.label.log" "${DATA_IMAGE}.label.log"
)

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
DATA_IMAGE="${OPENWAVE_DATA_IMAGE:-${IMAGE%.img}-data.img}"
[[ -f "$RUNTIME/System/Applications/com.openwave.shell/bin/ocean-launcher" ]]
for existing in "$IMAGE" "$DATA_IMAGE"; do
    if [[ -e "$existing" || -L "$existing" ]]; then
        echo "Refusing to overwrite existing image: $existing" >&2
        exit 1
    fi
done
python3 "$ROOT/scripts/prepare-openwave-boot.py" --rootfs "$RUNTIME" \
    --sdk "${OPENWAVE_SDK:-$ROOT/toolchain}" \
    --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}"
python3 "$ROOT/scripts/validate-systemd-rootfs.py" "$RUNTIME"
python3 "$ROOT/scripts/build-openwave-selinux.py" --verify-only \
    --sdk "${OPENWAVE_SDK:-$ROOT/toolchain}" \
    --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}" --stage "$RUNTIME"
make_split_images "$RUNTIME" "$IMAGE" "$DATA_IMAGE"
python3 "$ROOT/scripts/build-openwave-selinux.py" --verify-only \
    --sdk "${OPENWAVE_SDK:-$ROOT/toolchain}" \
    --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}" --stage "$RUNTIME"
echo "Created system image:   $IMAGE"
echo "Created userdata image: $DATA_IMAGE"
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
    [[ -d "$rootfs" && ! -L "$rootfs" ]] || { echo "No rootfs directory: $rootfs (build it with ./build-openwave -C out/gn-clean rootfs)" >&2; exit 1; }
    mkdir -p -- "$images"
    exec 8> "$images/.build.lock"
    flock -n 8 || { echo "Another image build is already running." >&2; exit 9; }
    local digest existing attempt
    digest="$(rootfs_digest "$rootfs")"
    existing="$(compgen -G "$images/OpenWave-*-$digest.img" | sort | tail -n 1 || true)"
    if [[ -n "$existing" ]]; then
        ln -sfn -- "$(basename -- "$existing")" "$images/OpenWave-latest.img"
        [[ -f "${existing%.img}-data.img" ]] && ln -sfn -- "$(basename -- "${existing%.img}-data.img")" "$images/OpenWave-latest-data.img"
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
        [[ -f "${existing%.img}-data.img" ]] && ln -sfn -- "$(basename -- "${existing%.img}-data.img")" "$images/OpenWave-latest-data.img"
        echo "rootfs is unchanged since $existing"
        exit 0
    fi
    local image
    image="$images/OpenWave-$(date -u +%Y%m%d-%H%M%S)-$digest.img"
    OPENWAVE_IMAGE_SIZE="${OPENWAVE_IMAGE_SIZE:-3G}" OPENWAVE_DATA_SIZE="${OPENWAVE_DATA_SIZE:-8G}" build_image "$snapshot" "$image" || { echo "Image build failed; nothing was published." >&2; exit 5; }
    [[ -s "$image" ]] || { echo "Image build reported success but $image does not exist." >&2; exit 6; }
    local data_image="${image%.img}-data.img"
    [[ -s "$data_image" ]] || { echo "Image build reported success but $data_image does not exist." >&2; exit 6; }
    ln -sfn -- "$(basename -- "$image")" "$images/OpenWave-latest.img"
    ln -sfn -- "$(basename -- "$data_image")" "$images/OpenWave-latest-data.img"
    printf '%s\n' "$digest" > "$image.rootfs-digest"
    echo "New images for rootfs $digest:"
    echo "  system:   $image"
    echo "  userdata: $data_image"
    echo "Boot them with: ./run-openwave --image $image --data-image $data_image run"
)
