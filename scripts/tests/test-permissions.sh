#!/usr/bin/env bash
# test-permissions.sh: tests the rules of permissiond, then builds a new image with applications that ask for permissions, starts it
# in QEMU and reads the results.
out=out/permission-validation
source "$(dirname -- "${BASH_SOURCE[0]}")/image.sh"
tests="$out/tests"

make_image
logged configure-tests.log openwave_cmake_configure -S "$ROOT/userspace/daemons/permissiond/tests" -B "$tests" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$OPENWAVE_CMAKE_TOOLCHAIN"
logged build-tests.log cmake --build "$tests" --parallel "${OPENWAVE_BUILD_JOBS:-4}"
libraries="$OPENWAVE_SYSROOT/usr/lib64:$OPENWAVE_SYSROOT/usr/lib:$OPENWAVE_SYSROOT/lib64"
logged policy-tests.log "$OPENWAVE_SYSROOT/lib64/ld-linux-x86-64.so.2" --library-path "$libraries" "$tests/permission-policy-tests"
logged compile-init.log "$OPENWAVE_SDK/bin/clang" "--target=$OPENWAVE_TARGET_TRIPLE" "--sysroot=$OPENWAVE_SYSROOT" \
    "$ROOT/userspace/daemons/permissiond/tests/init.c" -o "$out/init"

# Two applications, a file to choose, and sound cards that only exist for PipeWire
echo -n selected-file > "$out/selected.txt"
cat > "$out/audio.conf" <<'END'
context.objects = [
 { factory = adapter args = { factory.name = support.null-audio-sink node.name = qa-playback media.class = Audio/Sink audio.position = [ FL FR ] } }
 { factory = adapter args = { factory.name = support.null-audio-sink node.name = qa-capture media.class = Audio/Source audio.position = [ FL FR ] } }
]
END
{
    put_init "$out/init"
    put_folder /Data/Users/root/Documents
    put_file "$out/selected.txt" /Data/Users/root/Documents/permission-test.txt 0100644
    printf '%s\n' "mkdir /etc/pipewire" "mkdir /etc/pipewire/pipewire.conf.d"
    put_file "$out/audio.conf" /etc/pipewire/pipewire.conf.d/90-permission-qa.conf 0100644
    # The test itself takes the place of Settings, which may change permissions.
    echo "rm /System/Applications/com.openwave.settings/bin/ocean-settings"
    put_file "$tests/permission-runtime-tests" /System/Applications/com.openwave.settings/bin/ocean-settings
    put_file "$tests/permission-runtime-tests" /usr/libexec/permission-runtime-tests
    for name in a b; do
        jq -n --arg name "$name" '{schemaVersion: 1, id: "org.openwave.qa.permission-\($name)", name: "Permission Fixture \($name)",
            version: "1", executable: "bin/fixture", runtime: "openwave-qt", permissions: ["files.read", "camera"],
            sandbox: {enabled: true, profile: "standard", requires: ["selinux", "bubblewrap", "seccomp"]},
            arguments: ["--fixture-\($name)"]}' > "$out/fixture-$name.json"
        bundle=/Applications/org.openwave.qa.permission-$name
        put_folder "$bundle"
        put_folder "$bundle/bin"
        put_file "$tests/permission-runtime-tests" "$bundle/bin/fixture"
        put_file "$out/fixture-$name.json" "$bundle/manifest.json" 0100644
    done
} > "$out/inject.txt"
start_image "${PERMISSION_TEST_VNC_PORT:-5915}"
if ! grep -aqF "PERMISSION_QA_RESULT failures=0" "$out/results.log" || grep -aqF PERMISSION_QA_TIMEOUT "$out/results.log"; then
    echo "The permission tests failed; see $out/qemu.log" >&2
    exit 1
fi
echo "The permission tests passed: $out/qemu.log"
