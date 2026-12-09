#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SOURCE_ROOTFS="${1:?Usage: scripts/make-systemd-image.sh SOURCE_ROOTFS WORK_DIR IMAGE}"
WORK="${2:?Specify a work directory under out/}"
IMAGE="${3:?Specify a new image path}"

source "$ROOT/env.sh" >/dev/null 2>&1 || true
SDK="${OPENWAVE_SDK:-$ROOT/toolchain}"
export PATH="$SDK/bin:$PATH:/usr/sbin:/sbin"

[[ -d "$SOURCE_ROOTFS" && ! -L "$SOURCE_ROOTFS" ]] || { echo "No rootfs directory: $SOURCE_ROOTFS" >&2; exit 1; }
case "$(realpath -- "$WORK")" in
    "$ROOT"/out/*) ;;
    *) echo "Work directory must be below $ROOT/out" >&2; exit 1 ;;
esac
[[ ! -e "$IMAGE" && ! -L "$IMAGE" ]] || { echo "Refusing to overwrite existing image: $IMAGE" >&2; exit 1; }

RUNTIME="$WORK/rootfs"
mkdir -p -- "$WORK" "$(dirname -- "$IMAGE")"
if [[ "$(realpath -- "$SOURCE_ROOTFS")" != "$(realpath -m -- "$RUNTIME")" ]]; then
    rm -rf -- "$RUNTIME"
    cp -a -- "$SOURCE_ROOTFS" "$RUNTIME"
fi
python3 "$ROOT/scripts/stage-systemd-rootfs.py" --rootfs "$RUNTIME" ${OPENWAVE_DAEMONS_STAGE:+--daemons-stage "$OPENWAVE_DAEMONS_STAGE"}
if [[ "${OPENWAVE_TEST_CRASH:-0}" == 1 ]]; then
    mkdir -p -- "$RUNTIME/etc/systemd/system/multi-user.target.wants"
    printf '[Unit]\nDescription=Test-only crashing process\nAfter=systemd-coredump.socket multi-user.target\nWants=systemd-coredump.socket\n\n[Service]\nType=simple\nExecStart=/usr/bin/busybox timeout -s SEGV 1 /usr/bin/busybox sleep 30\n\n[Install]\nWantedBy=multi-user.target\n' > "$RUNTIME/etc/systemd/system/test-crash.service"
    ln -sf ../test-crash.service "$RUNTIME/etc/systemd/system/multi-user.target.wants/test-crash.service"
fi
if [[ "${OPENWAVE_TEST_PERMISSIVE:-0}" == 1 ]]; then
    mkdir -p -- "$RUNTIME/etc/systemd/system/openwave-selinux-enforcing.service.d"
    printf '[Service]\nExecStart=\nExecStart=/bin/busybox true\n' > "$RUNTIME/etc/systemd/system/openwave-selinux-enforcing.service.d/test-permissive.conf"
fi
if [[ "${OPENWAVE_BUILD_POLICY:-1}" == 1 ]]; then
    python3 "$ROOT/scripts/build-openwave-selinux.py" --sdk "$SDK" --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}" \
        --stage "$RUNTIME" --output "$WORK/policy-build"
fi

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
python3 "$ROOT/scripts/openwave-label-ext4.py" --rootfs "$RUNTIME" --image "$TEMP_IMAGE" --output "$LABELED_IMAGE"
[[ -s "$LABELED_IMAGE" ]] || { echo "ERROR: the labeled image was not produced; no image written" >&2; exit 1; }
ln -- "$LABELED_IMAGE" "$IMAGE"
mv -- "${LABELED_IMAGE}.label.log" "${IMAGE}.label.log"
echo "Created systemd test image: $IMAGE"
