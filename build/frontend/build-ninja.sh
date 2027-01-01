#!/bin/bash
# build-ninja.sh [--fetch] [--force] [--out FOLDER]: builds the Ninja from Android's sources that build-openwave uses. It can
# tell another program what it is doing. The commit is in build/prebuilts/manifest.json.
source "$(dirname "$0")/../tools/functions.sh"
read_options "out? fetch! force!" "$@"
root=$(cd "$(dirname "$0")/../.." && pwd)

pin=$(tr -d '\n' < "$root/build/prebuilts/manifest.json" | grep -oP '"ninja":\s*\{[^{}]*\}' | head -n 1)
pinned() { grep -oP "\"$1\":\s*\"\K[^\"]+" <<< "$pin"; }
commit=$(pinned commit) url=$(pinned url) version=$(pinned version)
out=${option[out]:-$root/$(pinned install_dir)}
source=$out/src program=$out/bin/ninja patches=("$root"/patches/ninja-aosp/*.patch)

works()
{
    [[ $("$program" --help 2>&1 || true) == *frontend_file* && $("$program" --version 2> /dev/null) == "$version" ]]
}

sum=$(
    for patch in "${patches[@]}"; do
        printf '%s\0' "${patch##*/}"
        cat "$patch"
        printf '\0'
    done | sha256sum
)
wanted="$commit ${sum%% *}"
if [[ -z ${option[force]} && -f $out/.stamp && $(< "$out/.stamp") == "$wanted" ]] && works; then
    echo "AOSP ninja ${commit:0:12} already built: $program"
    exit
fi

if [[ ! -d $source/.git ]] || ! git -C "$source" cat-file -e "$commit^{commit}" 2> /dev/null; then
    if [[ -z ${option[fetch]} ]]; then
        echo "The source of AOSP ninja is not here; --fetch downloads commit $commit from" >&2
        echo "  $url" >&2
        exit 2
    fi
    mkdir -p "$source"
    git -C "$source" init -q
    echo "fetching $url $commit"
    git -C "$source" fetch -q --depth 1 "$url" "$commit"
fi
git -C "$source" checkout -q -f "$commit"
git -C "$source" clean -q -f -d -x
[[ $(git -C "$source" rev-parse HEAD) == "$commit" ]] || fail "the source is not at the pinned commit $commit"
for patch in "${patches[@]}"; do
    git -C "$source" apply "$patch"
done
# Ninja builds itself with its own script, which is in Python. Without CXX it would take g++. env.sh sets the others for the
# phone's programs.
unset CFLAGS CPPFLAGS CXXFLAGS LDFLAGS AR CPATH CPLUS_INCLUDE_PATH LIBRARY_PATH
export CXX=${OPENWAVE_HOST_CXX:-/usr/bin/c++}
(cd "$source" && logged "$out/build.log" python3 configure.py --bootstrap)
mkdir -p "$out/bin"
cp "$source/ninja" "$program.part"
mv -f "$program.part" "$program"
works || fail "the new ninja has no --frontend_file, or is not version $version"
echo "$wanted" > "$out/.stamp"
echo "built $program"
