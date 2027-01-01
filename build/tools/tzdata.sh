#!/bin/bash
# tzdata.sh: compiles the time zones with zic, and sets the phone's time zone
source "$(dirname "$0")/functions.sh"
read_options "source stage version timezone zic? depfile? stamp" "$@"
source=$(realpath "${option[source]}") stage=${option[stage]} timezone=${option[timezone]}

version=
[[ ! -f $source/version ]] || version=$(< "$source/version")
[[ $version == "${option[version]}" ]] || fail "expected IANA tzdata ${option[version]} in $source, found ${version:-none}"
zones=(africa antarctica asia australasia europe northamerica southamerica etcetera factory backward)
tables=(zone.tab zone1970.tab zonenow.tab iso3166.tab)
files=("${zones[@]}" "${tables[@]}" LICENSE version)
for file in "${files[@]}"; do
    [[ -f $source/$file ]] || fail "$source/$file is missing"
done

rm -rf -- "$stage"
mkdir -p "$stage/usr/share/zoneinfo" "$stage/usr/share/licenses/tzdata" "$stage/etc"
stage=$(realpath "$stage")
(cd "$source" && "${option[zic]:-zic}" -d "$stage/usr/share/zoneinfo" "${zones[@]}")
[[ -f $stage/usr/share/zoneinfo/$timezone ]] || fail "unknown timezone: $timezone"
(cd "$source" && cp --preserve=mode,timestamps "${tables[@]}" "$stage/usr/share/zoneinfo" \
    && cp --preserve=mode,timestamps LICENSE "$stage/usr/share/licenses/tzdata")
echo "$timezone" > "$stage/etc/timezone"
ln -s "../usr/share/zoneinfo/$timezone" "$stage/etc/localtime"

sum=$({
    for file in "${files[@]}"; do
        printf '%s\0' "$file"
        cat "$source/$file"
    done
    printf %s "$timezone"
} | sha256sum)
echo "$version $timezone ${sum%% *}" | write_if_changed "${option[stamp]}"
if [[ -n ${option[depfile]} ]]; then
    printf '%s\0' "${files[@]/#/$source/}" | write_depfile "${option[depfile]}" "${option[stamp]}"
fi
echo "tzdata $version with $timezone"
