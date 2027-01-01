#!/bin/bash
# test-folders.sh: tests that two build folders never share a directory for this computer's programs or for the sysroot. GN
# only writes its files into four folders below out/; nothing is built.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
gn=${GN:-$root/out/gn/gn}
[[ -x $gn ]] && command -v ninja > /dev/null || { echo "needs GN (build/host/bootstrap-gn.sh) and ninja"; exit 2; }
mkdir -p "$root/out"
work=$(mktemp -d "$root/out/.folders-XXXXXX")
trap 'rm -rf "$work"' EXIT
failures=0

generate() # NAME [SETTING...]: leaves all commands of the build in NAME.commands
{
    "$gn" "--root=$root" gen "$work/$1" "--args=openwave_sysroot_mode=\"build\" ${*:2}" > "$work/$1.log" || { cat "$work/$1.log"; return 1; }
    ninja -C "$work/$1" -t commands all > "$work/$1.commands"
}
check() # DESCRIPTION COMMAND...
{
    if "${@:2}"; then echo "PASS $1"; else echo "FAIL $1"; failures=$((failures + 1)); fi
}
holds() { grep -qF -- "$2" "$work/$1.commands"; }
lacks() { ! grep -qE -- "$2" "$work/$1.commands"; }

jobs=()
for folder in 'first target_cpu="x64"' 'second target_cpu="x64"' 'arm target_cpu="arm64"' 'fixed target_cpu="x64" openwave_sysroot="//out/elsewhere"'; do
    generate $folder &
    jobs+=($!)
done
for job in "${jobs[@]}"; do
    wait "$job" || { echo "GN failed"; exit 1; }
done

for name in first second; do
    [[ $name == first ]] && other=second || other=first
    for folder in openwave-sysroot/x86_64-unknown-openwave openwave-sysroot-bootstrap/x86_64-unknown-openwave "openwave-host/linux-$(uname -m)"; do
        check "the $name one has its own $folder" holds $name "$work/$name/$folder"
    done
    check "the $name one doesn't use the $other one" lacks $name "$work/$other/"
    check "the $name one doesn't use a shared folder" lacks $name '/out/openwave-(host|sysroot)'
done
check "ARM64 has a sysroot of its own" holds arm "$work/arm/openwave-sysroot/aarch64-unknown-openwave"
check "ARM64 doesn't use the one for x86_64" lacks arm 'x86_64-unknown-openwave/usr'
check "a sysroot that was chosen is used" holds fixed "--sysroot=$root/out/elsewhere"
check "instead of the folder's own" lacks fixed "$work/fixed/openwave-sysroot/"
((failures == 0))
