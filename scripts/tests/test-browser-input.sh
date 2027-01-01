#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../steps/common.sh"
if (($# != 1)); then echo "Usage: scripts/tests/test-browser-input.sh NEW_TEST_IMAGE" >&2; exit 2; fi

build_test_browser_input() (
TASK_ROOT="$ROOT"
cd "$TASK_ROOT"
GN_BUILD="${OPENWAVE_GN_BUILD:-$ROOT/out/gn-clean}"
export OPENWAVE_ROOTFS="$GN_BUILD/rootfs"
source "$ROOT/env.sh" --build
QA_IMAGE="${1:?Usage: scripts/tests/test-browser-input.sh NEW_TEST_IMAGE}"
[[ ! -e "$QA_IMAGE" ]] || { echo "Refusing to overwrite $QA_IMAGE" >&2; exit 1; }
QA_OUTPUT="$TASK_ROOT/out/browser-touch-validation"
mkdir -p "$QA_OUTPUT"
"$ROOT/build-openwave" -C "$GN_BUILD" --no-interactive userspace > "$QA_OUTPUT/build.log" 2>&1
openwave_cmake_configure -S OceanLauncher/OceanBrowser/tests -B "$QA_OUTPUT/tests" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN"
cmake --build "$QA_OUTPUT/tests" --target browser-input-tests browser-input-init --parallel "${OPENWAVE_BUILD_JOBS:-4}"
"$ROOT/build-openwave" -C "$GN_BUILD" --no-interactive rootfs
bash scripts/make-image.sh "$OPENWAVE_ROOTFS" "$QA_IMAGE"
cat > "$QA_OUTPUT/input-test.json" <<'EOF'
{"schemaVersion":1,"id":"org.openwave.qa.browser-input","name":"Browser input tests","version":"1","executable":"bin/browser-input-tests","runtime":"openwave-qt","sandbox":{"enabled":true,"profile":"standard"},"permissions":[]}
EOF
QA_COMMANDS="$(mktemp "$QA_OUTPUT/install.XXXXXX")"
trap 'rm -f -- "$QA_COMMANDS"' EXIT
cat > "$QA_COMMANDS" <<EOF
write "$OPENWAVE_ROOTFS/init" /init.openwave
rm /init
write "$QA_OUTPUT/tests/browser-input-init" /init
sif /init mode 0100755
mkdir /Applications/org.openwave.qa.browser-input
sif /Applications/org.openwave.qa.browser-input mode 040755
mkdir /Applications/org.openwave.qa.browser-input/bin
sif /Applications/org.openwave.qa.browser-input/bin mode 040755
write "$QA_OUTPUT/tests/browser-input-tests" /Applications/org.openwave.qa.browser-input/bin/browser-input-tests
sif /Applications/org.openwave.qa.browser-input/bin/browser-input-tests mode 0100755
write "$QA_OUTPUT/input-test.json" /Applications/org.openwave.qa.browser-input/manifest.json
sif /Applications/org.openwave.qa.browser-input/manifest.json mode 0100644
write "$OPENWAVE_SYSROOT/usr/lib/libQt6Test.so.6" /usr/lib/libQt6Test.so.6
EOF
debugfs -w -f "$QA_COMMANDS" "$QA_IMAGE"
./run-openwave --image "$QA_IMAGE" --usb-wifi none --usb-bluetooth none \
    --audio-backend none --vnc-host 127.0.0.1 --vnc-port "${BROWSER_INPUT_VNC_PORT:-5910}" run \
    > "$QA_OUTPUT/qemu.log" 2>&1
rg -q 'BROWSER_INPUT_QA_EXIT=0' "$QA_OUTPUT/qemu.log"
echo "Browser input QEMU validation passed: $QA_OUTPUT/qemu.log"
)

build_test_browser_input "$@"
