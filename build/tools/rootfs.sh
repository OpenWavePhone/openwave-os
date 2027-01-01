#!/bin/bash
# rootfs.sh: puts the phone's runtime tree together with openwave-tool assemble-rootfs
source "$(dirname "$0")/functions.sh"
read_options "root base stage sysroot sdk triple mesa-record output report input-glob+ depfile stamp" "$@"
root=$(realpath "${option[root]}") base=$(realpath -m "${option[base]}") output=$(realpath -m "${option[output]}")
report=$(realpath -m "${option[report]}")
[[ -d $base ]] || fail "the base tree $base is missing"

rm -rf -- "$output"
mkdir -p "$(dirname "$output")" "$(dirname "$report")"
OPENWAVE_SDK=$(realpath "${option[sdk]}") OPENWAVE_TARGET_TRIPLE=${option[triple]} \
    OPENWAVE_SYSROOT=$(realpath "${option[sysroot]}") OPENWAVE_RUNTIME_STAGE=$(realpath "${option[stage]}") \
    OPENWAVE_MESA_RECORD=$(realpath "${option[mesa-record]}") OPENWAVE_ROOTFS=$output OPENWAVE_ROOTFS_REPORT=$report \
    "$root/scripts/openwave-tool" assemble-rootfs --base "$base" < /dev/null

# Only root may change the system's files. /tmp and folders like it are open to everyone, but have the sticky bit.
find "$output" -mindepth 1 ! -type l -perm /022 ! -perm -1000 -exec chmod go-w {} +
leftovers=("$(dirname "$output")"/.rootfs-*)
((${#leftovers[@]} == 0)) || fail "the step left temporary trees behind: ${leftovers[*]}"

{
    find "$base" -type f -print0
    while read -r pattern; do
        printf '%s\0' $pattern
    done <<< "${option[input-glob]}"
    printf '%s\0' "$root/scripts/openwave-tool"
    find "$root/scripts/tool" -maxdepth 1 -type f -print0
} | write_depfile "${option[depfile]}" "${option[stamp]}"
sum_of_tree "$output" | write_if_changed "${option[stamp]}"
echo "runtime tree: $output"
