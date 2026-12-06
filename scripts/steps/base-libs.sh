#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_base_libs() (
    source "$ROOT/env.sh" --build
    local only="${1:-}" lib marker
    for entry in openssl:libssl.so pcre2:libpcre2-8.a libxcrypt:libcrypt.so libffi:libffi.so libpng:libpng16.so libjpeg-turbo:libjpeg.so; do
        lib="${entry%%:*}"; marker="$OPENWAVE_SYSROOT/usr/lib64/${entry#*:}"
        [[ -n "$only" && "$only" != "$lib" ]] && continue
        run_dep "$lib" "$marker" bash "$ROOT/scripts/build-base-libs.sh" "$lib"
    done
)

build_base_libs "$@"
