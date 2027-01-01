# image.sh: for tests that build an image of their own, put programs into it, start it in QEMU and read what it says. They source it
# with the path of the new image, after setting $out, where the logs go. It enters the project's folder and sets $image.
source "$(dirname -- "${BASH_SOURCE[0]}")/../steps/common.sh"
if (($# != 1)); then echo "Usage: scripts/tests/$(basename -- "$0") NEW_TEST_IMAGE" >&2; exit 2; fi
image=$(realpath -m -- "$1")
if [[ -e $image || -L $1 ]]; then echo "The test image must not exist yet: $1" >&2; exit 2; fi
source "$ROOT/env.sh" --build
if [[ ! -f $OPENWAVE_ROOTFS/init ]]; then
    echo "This test still needs a root file system that starts with /init, and $OPENWAVE_ROOTFS doesn't have one." >&2
    exit 1
fi
out=$ROOT/$out
mkdir -p "$out"
cd "$ROOT"

logged() # LOG COMMAND...
{
    if ! "${@:2}" > "$out/$1" 2>&1; then
        tail -n 20 "$out/$1" >&2
        echo "$(basename -- "$2") failed; the rest is in $out/$1" >&2
        exit 1
    fi
}

# make_image: with the kernel and the userspace as they are now
make_image()
{
    logged kernel.log "$ROOT/build-openwave" kernel
    logged build.log "$ROOT/build-openwave" userspace
    logged image.log "$ROOT/scripts/make-image.sh" "$OPENWAVE_ROOTFS" "$image"
}
# put_init FILE: the image starts with this one, which starts the real one as /init.openwave
put_init() { printf '%s\n' "write \"$OPENWAVE_ROOTFS/init\" /init.openwave" "rm /init"; put_file "$1" /init; }
put_file() # FILE PATH [MODE]
{
    printf '%s\n' "write \"$1\" $2" "sif $2 mode ${3:-0100755}" "sif $2 uid 0" "sif $2 gid 0"
}
put_folder() { printf '%s\n' "mkdir $1" "sif $1 mode 040755"; }

# start_image PORT: first with what $out/inject.txt, the commands for debugfs, puts into it
start_image()
{
    logged inject.log debugfs -w -f "$out/inject.txt" "$image"
    if grep -q "File not found" "$out/inject.log"; then
        echo "The tests didn't get into the image; see $out/inject.log" >&2
        exit 1
    fi
    logged qemu.log "$ROOT/run-openwave" --image "$image" --usb-wifi none --usb-bluetooth none --audio-backend none \
        --vnc --vnc-host 127.0.0.1 --vnc-port "$1" run
    # A message from the kernel can land in the middle of a line, so those go first.
    tr -d '\0' < "$out/qemu.log" | LC_ALL=C sed -zE 's/\[ *[0-9]+\.[0-9]+\][^\n]*\n//g' > "$out/results.log"
}
