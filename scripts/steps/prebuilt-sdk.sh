#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

digest=40722e968a06f2c62c771a8a1baa0e0b34bdb8c50aeaba68b88598bf5b040968
name="openwave-sdk-$prebuilt_target"
url="https://github.com/OpenWavePhone/toolchain-prebuilt/releases/download/$prebuilt_tag/$name.tar.gz"
parent=$(dirname -- "$prebuilt_sdk")
cache="$ROOT/out/downloads"
archive="$cache/openwave-sdk-$prebuilt_tag-$prebuilt_target.tar.gz"
mkdir -p "$parent" "$cache"
exec 9>"$parent/.install.lock"
flock 9
if [[ -d "$prebuilt_sdk" ]]; then
    if [[ -x "$prebuilt_sdk/bin/clang" && -f "$prebuilt_sdk/cmake/openwave-x86_64.ini" &&
          -d "$prebuilt_sdk/sysroot/$prebuilt_target/usr/include" &&
          -f "$prebuilt_sdk/.archive-sha256" && $(<"$prebuilt_sdk/.archive-sha256") == "$digest" ]]; then
        echo "Using $prebuilt_tag SDK at $prebuilt_sdk"
        exit 0
    fi
    echo "Incomplete or different SDK at $prebuilt_sdk" >&2
    exit 1
fi
stage=$(mktemp -d "$parent/.install.XXXXXXXX")
trap 'rm -r -- "$stage"' EXIT
verified() {
    printf '%s  %s\n' "$digest" "$1" | sha256sum --check --status
}
if [[ ! -f "$archive" ]] || ! verified "$archive"; then
    curl --fail --location --retry 3 --output "$stage/download" "$url"
    if ! verified "$stage/download"; then
        echo "SHA-256 mismatch for $url" >&2
        exit 1
    fi
    mv -fT -- "$stage/download" "$archive"
fi
tar -xzf "$archive" --no-same-owner -C "$stage"
tree="$stage/$name"
python3 "$ROOT/cross/generate-meson.py" --sdk "$prebuilt_sdk" --staging-sdk "$tree" --target "$prebuilt_target"
"$tree/bin/clang" --version
printf '%s\n' "$digest" > "$tree/.archive-sha256"
mv -T -- "$tree" "$prebuilt_sdk"
echo "Installed $prebuilt_tag SDK at $prebuilt_sdk"
