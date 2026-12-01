#!/usr/bin/env bash
# Separate kernel output; never changes the reference configuration or image.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/env.sh" --build
[[ "$OPENWAVE_TARGET_TRIPLE" == x86_64-unknown-openwave ]] || exit 2
# Kbuild resolves a relative O= against the kernel tree, not the caller.
BUILD="$(realpath -m -- "${1:-$ROOT/out/linux-waydroid}")"
if (( $# > 1 )); then
    echo 'The legacy base-config argument is ignored. Edit the repository root kernel.config.' >&2
fi
[[ "$(realpath -m "$BUILD")" != "$(realpath "$ROOT/out/linux")" ]] || {
    echo 'Refusing to replace the reference kernel output' >&2; exit 2;
}
export OPENWAVE_KERNEL_BUILD="$BUILD"
exec "$ROOT/build-openwave" kernel
