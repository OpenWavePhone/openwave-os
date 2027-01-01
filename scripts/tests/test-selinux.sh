#!/usr/bin/env bash
# test-selinux.sh: builds a new image with programs that test SELinux from the inside, starts it in QEMU and reads the results.
out=out/selinux-validation/runtime
source "$(dirname -- "${BASH_SOURCE[0]}")/image.sh"
tests="$ROOT/userspace/security/selinux/tests"

make_image
for name in runtime init; do
    logged "compile-$name.log" "$OPENWAVE_SDK/bin/clang" "--target=$OPENWAVE_TARGET_TRIPLE" "--sysroot=$OPENWAVE_SYSROOT" \
        -O2 -Wall -Wextra -Werror "$tests/$name.c" -lselinux -o "$out/$name"
done
{ put_init "$out/init"; put_file "$out/runtime" /usr/libexec/selinux-qa; } > "$out/inject.txt"
start_image "${SELINUX_QA_VNC_PORT:-5917}"
if ! grep -aqF "SELINUX_QA_EXIT=0" "$out/results.log" || grep -aF "SELINUX_QA FAIL" "$out/results.log" >&2; then
    echo "The SELinux tests failed; see $out/qemu.log" >&2
    exit 1
fi
echo "The SELinux tests passed: $out/qemu.log"
