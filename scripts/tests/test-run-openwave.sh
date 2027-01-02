#!/bin/bash
# Checks what ./run-openwave would start, with small scripts in the place of QEMU and TestScreen. No phone is started.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
unset "${!OPENWAVE_@}" QEMU_BIN GDK_BACKEND WAYLAND_DISPLAY DISPLAY
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tools=$work/tools args=$work/qemu-args asked=$work/asked
failures=0 checks=0

script() { mkdir -p "${1%/*}"; printf '#!/bin/sh\n%s\n' "$2" > "$1"; chmod +x "$1"; }
have() { for file; do mkdir -p "${file%/*}"; : >> "$file"; done; }
fresh() {
    rm -rf "${work:?}"/*
    script "$tools/qemu-system-x86_64" 'case "$*" in
"-device help") printf "name \"%s\"\n" ${TEST_DEVICES:-virtio-vga-gl} ;;
"-display help") printf "gtk\nsdl\negl-headless\n" ;;
"-accel help") echo tcg ;;
*) printf "%s\n" "$@" > "$TEST_ARGS"; echo "${GDK_BACKEND:-none}" > "$TEST_ARGS.gdk" ;;
esac'
    script "$tools/qemu-system-aarch64" "exec $tools/qemu-system-x86_64 \"\$@\""
    script "$tools/qemu-img" 'exit 0'
    have "$work/bzImage" "$work/disk.img"
}

# start COMMAND...: leaves the exit code in $code, and the errors in $errors
start() {
    rm -f "$args" "$args.gdk" "$asked"
    errors=$(PATH=$tools:$PATH TEST_ARGS=$args "$@" 2>&1 >/dev/null)
    code=$?
}
quiet=(--usb-wifi none --usb-bluetooth none --audio-backend none)
# qemu OPTIONS...: plain QEMU for an x86_64 phone, with the files in $work
qemu() {
    start env QEMU_BIN="$tools/qemu-system-x86_64" OPENWAVE_QEMU_VNC_HOST=127.0.0.1 OPENWAVE_QEMU_ARCH=x86_64 \
        "$root/run-openwave" --root "$work" ${kernel---kernel "$work/bzImage"} --image "$work/disk.img" "${quiet[@]}" "$@" run
}

check() { # DESCRIPTION COMMAND...
    checks=$((checks + 1))
    "${@:2}" && return
    failures=$((failures + 1))
    echo "FAILED: $1 (exit code $code)"
    [ -z "$errors" ] || echo "$errors" | sed 's/^/    /' | head -5
}
after() { grep -xF -A1 -e "$1" "$args" 2>/dev/null | sed -n 2p; }
is() { [ "$(after "$1")" = "$2" ] || { echo "    $1 is '$(after "$1")'"; false; }; }
passed() { grep -qxF -e "$1" "$args"; }
without() { [ -f "$args" ] && ! passed "$1"; }
mentions() { grep -qF -e "$1" "$args"; }
says() { [[ $errors == *"$1"* ]]; }
ends() { [ "$code" = "$1" ]; }
not_started() { [ ! -e "$args" ] && [ ! -e "$asked" ]; }
refused() { ends 2 && not_started; }

fresh
for option in --window --qemu-window; do
    qemu $option
    check "$option opens a window" is -display gtk,gl=on,zoom-to-fit=off
    check "$option has no VNC" without -vnc
done
for port in 5900 5901 65535; do
    qemu --vnc --vnc-port $port
    check "VNC port $port" is -vnc "127.0.0.1:$((port - 5900))"
    check "VNC port $port draws without a window" is -display egl-headless
done
qemu
check "VNC is the default" passed -vnc
check "a phone can restart without ending QEMU" without -no-reboot
qemu --vnc-host none
check "VNC can be turned off" without -vnc
for format in raw qcow2; do
    qemu --image-format $format
    check "QEMU is told the format $format" mentions "file=$work/disk.img,format=$format"
done
qemu --image-format auto
check "another format is refused" refused
check "another format is explained" says "Unsupported image format"

have "$work/out/linux/arch/x86/boot/bzImage"
kernel= qemu
check "the kernel that was built is the default" is -kernel "$work/out/linux/arch/x86/boot/bzImage"

for options in "--window --vnc" "--vnc --qemu-window"; do
    qemu $options
    check "$options is refused" refused
    check "$options is explained" says "Choose either"
done
for port in 5899 65536 0 abc ""; do
    qemu --vnc --vnc-port "$port"
    check "the port '$port' is refused" refused
done
for options in "--window --display egl-headless" "--vnc --display gtk,gl=on"; do
    qemu $options
    check "$options is refused" refused
done
start env OPENWAVE_QEMU_ARCH=x86_64 "$root/run-openwave" --root "$work" --vnc-port
check "a missing port is refused" refused
check "a missing port is explained" says "Missing value"

# The phone has the same processor as this computer, unless something else is asked for.
for pair in x86_64:ttyS0 aarch64:ttyAMA0 riscv64:ttyS0; do
    script "$tools/uname" "echo ${pair%:*}"
    start env QEMU_BIN="$tools/qemu-system-x86_64" "$root/run-openwave" --root "$work" --kernel "$work/bzImage" --image "$work/disk.img" \
        "${quiet[@]}" --vnc-host 127.0.0.1 run
    check "the console of ${pair%:*}" mentions "console=${pair#*:},"
done
qemu --arch riscv64
check "another processor is refused" refused

for kind in x86_64:openwave:x86/boot/bzImage aarch64:openwave-aarch64:arm64/boot/Image; do
    fresh
    IFS=: read -r arch folder image <<< "$kind"
    build=$work/out/$folder
    have "$build/kernel/build/arch/$image" "$build/disk/system.img" "$build/disk/userdata.img"
    built() {
        start env QEMU_BIN="$tools/qemu-system-x86_64" "$root/run-openwave" --root "$work" --arch "$arch" "${quiet[@]}" --vnc-host 127.0.0.1 run
    }
    built
    check "the $arch kernel of the build" is -kernel "$build/kernel/build/arch/$image"
    check "the $arch system disk of the build" mentions "$build/disk/system.img"
    check "the $arch data disk of the build" mentions "$build/disk/userdata.img"
    have "$work/out/linux/arch/$image" "$work/out/disk/system.img"
    built
    check "the $arch kernel in out/linux wins" is -kernel "$work/out/linux/arch/$image"
    check "the disk in out/disk wins" mentions "$work/out/disk/system.img"
    check "nothing is mixed for $arch" eval '! mentions "$build"'
done

# An ARM64 phone in plain QEMU
fresh
have "$work/out/linux/arch/arm64/boot/Image"
arm64() {
    start env "$@" "$root/run-openwave" --root "$work" --image "$work/disk.img" "${quiet[@]}" --arch aarch64 ${window:---vnc-host 127.0.0.1} run
}
arm64 TEST_DEVICES="virtio-gpu-gl-pci virtio-gpu-pci"
check "an ARM64 kernel" is -kernel "$work/out/linux/arch/arm64/boot/Image"
check "the virt board" mentions virt
check "its console" mentions console=ttyAMA0,115200
check "it waits for its disk" mentions " rootdelay=2"
check "it has VNC" passed -vnc
check "3D through VirGL" mentions virtio-gpu-gl-pci,
check "3D without a window" is -display egl-headless
arm64 TEST_DEVICES=virtio-gpu-pci
check "drawing without VirGL" mentions virtio-gpu-pci,
window=--window
for desktop in "WAYLAND_DISPLAY=wayland-0 DISPLAY=:0=x11" "WAYLAND_DISPLAY=wayland-0=none" "WAYLAND_DISPLAY=wayland-0 DISPLAY=:0 GDK_BACKEND=wayland=wayland"; do
    arm64 TEST_DEVICES=virtio-gpu-gl-pci ${desktop%=*}
    check "the window for ${desktop%=*}" [ "$(cat "$args.gdk")" = "${desktop##*=}" ]
done

# TestScreen, in the place of plain QEMU. phone OPTIONS... starts it on an ARM64 computer where everything is there.
# machine, ready, built, builds and installed change that.
fresh
phone() {
    local source=$work/platform/testscreen build=$work/out/openwave-aarch64
    local program=$build/testscreen/bin/testscreen
    have "$source/CMakeLists.txt" "$source/src/main.cpp" "$source/window/main.cpp" "$build/testscreen/bin/keep" \
        "$build/kernel/build/arch/arm64/boot/Image" "$build/disk/system.img" "$build/disk/userdata.img"
    script "$work/made" "[ \"\$*\" != check ] || ${ready:-true} || { echo 'TestScreen needs: a kernel'; exit 1; }
[ \"\$*\" = check ] || printf '%s\n' \"\$OPENWAVE_BUILD\" \"\$@\" > '$asked'"
    script "$source/parts.sh" "echo \"builds \$*\"; ${builds:-true} && cp '$work/made' '$program'"
    rm -f "$program"
    ${built:-true} && cp "$work/made" "$program"
    ${installed:-true} || rm "$source/parts.sh"
    script "$tools/uname" "echo ${machine:-aarch64}"
    start env OPENWAVE_ROOT="$work" TEST_DEVICES=virtio-gpu-gl-pci ${with-} "$root/run-openwave" "$@"
}
got() { ends 0 && [ ! -e "$args" ] && [ "$(cat "$asked")" = "$(printf '%s\n' "$work/out/openwave-aarch64" "$@")" ]; }
plain() { ends 0 && [ ! -e "$asked" ] && [ -e "$args" ]; }

phone
check "TestScreen starts" got start
check "it isn't built again" eval '! says builds'
phone run
check "run starts it too" got start
phone --diagnostics
check "the diagnostic port" got start --diagnostics=2323
phone --diagnostics --diagnostics-port 4000 run
check "another diagnostic port" got start --diagnostics=4000
phone --memory 1500 --cpus 2 --resolution 720x1280 --append 'a b --c'
check "size and kernel options" got start --memory=1500 --cpus=2 --resolution=720x1280 '--append=a b --c'
phone --keep-data --openwave-kernel --silent --no-window --engine qemu
check "its own options" got start --keep-data --openwave-kernel --silent --no-window --engine=qemu
phone --vnc --vnc-host 127.0.0.1
check "VNC" got start --vnc=127.0.0.1:5900
phone --vnc-port 5907 --vnc-host 127.0.0.1 --keep-data
check "VNC at another port" got start --keep-data --vnc=127.0.0.1:5907
with="OPENWAVE_QEMU_VNC_HOST=127.0.0.1 OPENWAVE_QEMU_VNC_PORT=5901" phone
check "VNC from variables" got start --vnc=127.0.0.1:5901
with=OPENWAVE_QEMU_VNC_HOST=none phone
check "no VNC" got start
with="OPENWAVE_QEMU_CPUS=3 OPENWAVE_QEMU_MEMORY=1200" phone --cpus 2
check "an option wins over a variable" got start --memory=1200 --cpus=3 --cpus=2
phone off
check "off" got off
phone call +1555 5
check "a call" got call +1555 5
phone text +1555 'Hello there --window'
check "a text message" got text +1555 'Hello there --window'

built=false phone
check "it is built when it isn't there" says "builds testscreen"
check "and then starts" got start
later=$work/platform/testscreen/src/new.cpp
have "$later"
touch -d '+1 minute' "$later"
phone off
check "it is built again after a change" says "builds testscreen"
rm "$later"
built=false builds=false phone
check "plain QEMU if it can't be built" plain
check "which is explained" says "TestScreen could not be built"
for options in "--runner testscreen" off; do
    built=false builds=false phone $options
    check "$options needs TestScreen" ends 1
done
built=false installed=false phone off
check "its source is missing" ends 1
check "how to get the source" says "git submodule update --init platform/testscreen"

ready=false phone
check "plain QEMU if a part is missing" plain
check "the missing part" says "TestScreen needs: a kernel"
check "the change to QEMU" says "Starting plain QEMU instead"
for options in "--runner testscreen" --keep-data check; do
    ready=false phone $options
    check "$options without all parts" eval 'ends 1 && not_started'
done
phone check
check "check with all parts" ends 0

for options in "--runner qemu --vnc-host 127.0.0.1" "--runner qemu" --window "--display egl-headless"; do
    phone $options
    check "$options asks for plain QEMU" plain
done
for setting in OPENWAVE_RUNNER=qemu OPENWAVE_QEMU_DISPLAY=egl-headless; do
    with=$setting phone
    check "$setting asks for plain QEMU" plain
done
installed=false phone
check "plain QEMU without TestScreen's source" plain
have "$work/out/linux/arch/x86/boot/bzImage"
machine=x86_64 phone --image "$work/disk.img"
check "plain QEMU on other computers" plain
for options in "--keep-data --window" "--runner testscreen --window" "--vnc --window" "--runner qemu --silent" "--runner qemu --engine qemu" \
    "--runner other" --runner --engine; do
    phone $options
    check "$options is refused" refused
done

echo "$((checks - failures)) passed, $failures failed"
[ "$failures" = 0 ]
