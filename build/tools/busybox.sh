#!/bin/bash
# busybox.sh: puts BusyBox, and the links for the commands that the phone has from it, into a stage
source "$(dirname "$0")/functions.sh"
read_options "raw stage readelf machine? applet+ stamp" "$@"
raw=${option[raw]} stage=${option[stage]} machine=${option[machine]:-Advanced Micro Devices X86-64}

[[ -f $raw/bin/busybox ]] || fail "$raw/bin/busybox is missing"
header=$("${option[readelf]}" -h "$raw/bin/busybox")
[[ $header == *"$machine"* ]] || fail "$raw/bin/busybox is not a $machine ELF"
mapfile -t applets < <(printf '%s\n' sh ${option[applet]} | LC_ALL=C sort -u)
missing=$(LC_ALL=C comm -23 <(printf '%s\n' "${applets[@]}") <(find "$raw" -type l -printf '%f\n' | LC_ALL=C sort -u))
[[ -z $missing ]] || fail "the BusyBox install did not create the applet" $missing

rm -rf -- "$stage"
mkdir -p "$stage/bin"
cp --preserve=mode,timestamps "$raw/bin/busybox" "$stage/bin/busybox"
for applet in "${applets[@]}"; do
    ln -s busybox "$stage/bin/$applet"
done
{
    echo "$(sha256_of "$stage/bin/busybox")  bin/busybox"
    printf 'bin/%s -> busybox\n' "${applets[@]}"
} | write_if_changed "${option[stamp]}"
echo "busybox stage: ${#applets[@]} applets"
