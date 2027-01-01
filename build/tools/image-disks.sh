#!/bin/bash
# image-disks.sh: makes the system disk and the user disk from the tree that is ready to start
source "$(dirname "$0")/functions.sh"
read_options "root sdk triple tree output image-size? data-size? min-free-gb? stamp" "$@"
root=$(realpath "${option[root]}") sdk=$(realpath "${option[sdk]}") tree=$(realpath "${option[tree]}") stamp=$(realpath -m "${option[stamp]}")
mkdir -p "${option[output]}"
output=$(realpath "${option[output]}")

exec 9> "$output/.build.lock"
flock -n 9 || fail "Another disk build is already running."
free=$(($(df -B1 --output=avail "$output" | tail -n 1) / (1 << 30)))
((free >= ${option[min-free-gb]:-12})) || fail "Only $free GiB free in $output; not building."

export ROOT=$root PATH=$sdk/bin:$PATH:/usr/sbin:/sbin OPENWAVE_SDK=$sdk OPENWAVE_TARGET_TRIPLE=${option[triple]} \
    OPENWAVE_IMAGE_SIZE=${option[image-size]:-3G} OPENWAVE_DATA_SIZE=${option[data-size]:-16G}
work=$(mktemp -d "$output/.new.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cd "$root"
(
    source "$root/scripts/steps/image-functions.sh"
    make_split_images "$tree" "$work/system.img" "$work/userdata.img"
) < /dev/null
scripts/openwave-tool selinux --verify-only --sdk "$sdk" --target "${option[triple]}" --stage "$tree"

[[ ! -f $output/system.img ]] || mv -f "$output/system.img" "$output/system.img.previous"
mv -f "$work/system.img" "$output/system.img"
[[ ! -f $work/system.img.label.log ]] || mv -f "$work/system.img.label.log" "$output/system.img.label.log"
if [[ -f $output/userdata.img ]]; then
    echo "Kept your existing userdata disk."
else
    mv "$work/userdata.img" "$output/userdata.img"
    [[ ! -f $work/userdata.img.label.log ]] || mv -f "$work/userdata.img.label.log" "$output/userdata.img.label.log"
fi
cp scripts/steps/disks.md "$output/MOUNTING.md"
sha256_of "$output/system.img" | write_if_changed "$stamp"
echo "System disk:   $output/system.img"
echo "Userdata disk: $output/userdata.img"
