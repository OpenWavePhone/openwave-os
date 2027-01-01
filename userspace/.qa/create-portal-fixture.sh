#!/bin/bash
# create-portal-fixture.sh FILE: makes the picture for the portal test of Settings, a PNG that is always the same
set -euo pipefail
export LC_ALL=C
(($# == 1)) || { echo "usage: create-portal-fixture.sh FILE" >&2; exit 2; }
width=768 height=1366
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

big_endian() { printf "$(printf '\\x%02x' $(($1 >> 24 & 255)) $(($1 >> 16 & 255)) $(($1 >> 8 & 255)) $(($1 & 255)))"; }
# The end of a gzip file is the CRC that PNG needs too, in the other byte order, and the size
crc() { gzip -cn "$1" | tail -c 8 | od -An -N4 -tu4 --endian=little; }
chunk() # NAME, with its contents from standard input
{
    { printf %s "$1"; cat; } > "$work/chunk"
    big_endian $(($(stat -c %s "$work/chunk") - 4))
    cat "$work/chunk"
    big_endian $(crc "$work/chunk")
}

# Every row has one color. a and b are the two halves of the Adler checksum behind the pixels.
a=1 b=0 columns=$(seq $width)
for ((y = 0; y < height; y++)); do
    red=$((32 + y * 120 / height)) green=90 blue=150
    printf -v pixel '\\x%02x' $red $green $blue
    printf -v row "$pixel%.0s" $columns
    printf '\0%b' "$row"
    sum=$((red + green + blue))
    b=$((b + a + 3 * width * a + 3 * sum * width * (width - 1) / 2 + width * (3 * red + 2 * green + blue)))
    a=$(((a + width * sum) % 65521)) b=$((b % 65521))
done > "$work/pixels"
{
    printf '\x89PNG\r\n\x1a\n'
    { big_endian $width; big_endian $height; printf '\x08\x02\0\0\0'; } | chunk IHDR
    { printf '\x78\x9c'; gzip -cn "$work/pixels" | tail -c +11 | head -c -8; big_endian $((b << 16 | a)); } | chunk IDAT
    chunk IEND < /dev/null
} > "$work/picture"

if [[ -e $1 ]]; then
    cmp -s "$work/picture" "$1" || { echo "create-portal-fixture.sh: $1 is another file, and stays" >&2; exit 1; }
else
    mkdir -p "$(dirname "$1")"
    cp "$work/picture" "$1"
fi
