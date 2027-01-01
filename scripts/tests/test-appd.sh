#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../steps/common.sh"
if (($# != 1)); then echo "Usage: scripts/tests/test-appd.sh NEW_TEST_IMAGE" >&2; exit 2; fi

build_test_appd() (
TASK_ROOT="$ROOT"
cd "$TASK_ROOT"
GN_BUILD="${OPENWAVE_GN_BUILD:-$ROOT/out/gn-clean}"
export OPENWAVE_ROOTFS="$GN_BUILD/rootfs"
source "$ROOT/env.sh" --build
QA_IMAGE="${1:?Usage: scripts/tests/test-appd.sh NEW_TEST_IMAGE}"
[[ ! -e "$QA_IMAGE" ]] || { echo "Refusing to overwrite $QA_IMAGE" >&2; exit 1; }
QA_OUTPUT="$TASK_ROOT/out/appd-validation"
mkdir -p "$QA_OUTPUT"
"$ROOT/build-openwave" -C "$GN_BUILD" --no-interactive userspace > "$QA_OUTPUT/build.log" 2>&1
for project in daemons/appd/tests sdk/libopenwave-applications/tests; do
    build="${project#daemons/}"
    build="$QA_OUTPUT/${build//\//-}"
    openwave_cmake_configure -S "userspace/$project" -B "$build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN"
    cmake --build "$build" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
done
"$ROOT/build-openwave" -C "$GN_BUILD" --no-interactive rootfs
bash scripts/make-image.sh "$OPENWAVE_ROOTFS" "$QA_IMAGE"
# Settings gets its picture as the icon. With 170 KB, it is larger than what appd allows for the rest of a manifest.
jq -c '.icon = "share/icons/icon.png"' "$OPENWAVE_ROOTFS/System/Applications/com.openwave.settings/manifest.json" > "$QA_OUTPUT/settings-manifest.json"
QA_COMMANDS="$(mktemp "$QA_OUTPUT/install.XXXXXX")"
trap 'rm -f -- "$QA_COMMANDS"' EXIT
cat > "$QA_COMMANDS" <<EOF
write "$OPENWAVE_ROOTFS/init" /init.openwave
rm /init
write "$QA_OUTPUT/appd-tests/appd-qa-init" /init
write "$QA_OUTPUT/appd-tests/appd-qa" /usr/libexec/appd-qa
sif /usr/libexec/appd-qa mode 0100755
write "$QA_OUTPUT/appd-tests/appd-folder-tests" /usr/libexec/appd-folder-tests
sif /usr/libexec/appd-folder-tests mode 0100755
write "$QA_OUTPUT/appd-client-tests/application-channel-tests" /usr/libexec/application-channel-tests
write "$QA_OUTPUT/appd-client-tests/application-layout-tests" /usr/libexec/application-layout-tests
write "$OPENWAVE_SYSROOT/usr/lib/libQt6Test.so.6" /usr/lib/libQt6Test.so.6
rm /System/Applications/com.openwave.settings/manifest.json
write "$QA_OUTPUT/settings-manifest.json" /System/Applications/com.openwave.settings/manifest.json
sif /System/Applications/com.openwave.settings/manifest.json mode 0100644
write "$ROOT/OceanLauncher/OceanSettings/assets/icon.png" /System/Applications/com.openwave.settings/share/icons/icon.png
sif /System/Applications/com.openwave.settings/share/icons/icon.png mode 0100644
EOF
debugfs -w -f "$QA_COMMANDS" "$QA_IMAGE"
./run-openwave --image "$QA_IMAGE" --usb-wifi none --usb-bluetooth none \
    --audio-backend none --vnc-host 127.0.0.1 --vnc-port "${APPD_QA_VNC_PORT:-5909}" run \
    > "$QA_OUTPUT/qemu.log" 2>&1
rg -q 'APPD_QA_RESULT failures=0' "$QA_OUTPUT/qemu.log"
rg -q 'APPD_QA_EXIT=0' "$QA_OUTPUT/qemu.log"
echo "appd QEMU validation passed: $QA_OUTPUT/qemu.log"
)

build_test_appd "$@"
