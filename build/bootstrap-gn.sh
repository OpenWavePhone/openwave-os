#!/usr/bin/env bash
set -Eeuo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SOURCE="$ROOT/build/gn"
OUT="${OPENWAVE_GN_OUT:-$ROOT/out/gn}"
JOBS="${OPENWAVE_BUILD_JOBS:-4}"

[[ -f "$SOURCE/build/gen.py" ]] || {
    echo "GN source missing: run 'git submodule update --init build/gn'" >&2
    exit 1
}
revision="$(git -C "$SOURCE" rev-parse HEAD)"
if [[ -x "$OUT/gn" && -f "$OUT/gn.revision" && "$(<"$OUT/gn.revision")" == "$revision" ]]; then
    echo "gn $revision is up to date: $OUT/gn"
    exit 0
fi
mkdir -p "$OUT"
export CXX="${CXX:-clang++}" AR="${AR:-llvm-ar}"
export LD="${LD:-$CXX}"
python3 "$SOURCE/build/gen.py" --out-path "$OUT"
nice -n 10 ninja -C "$OUT" -j "$JOBS" gn
printf '%s\n' "$revision" > "$OUT/gn.revision"
"$OUT/gn" --version
echo "Built $OUT/gn from $revision"
