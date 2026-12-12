set -Eeuo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
STEPS="$ROOT/scripts/steps"
prebuilt_tag=llvmorg-v23.1.6
prebuilt_target=x86_64-unknown-openwave
prebuilt_sdk="$ROOT/out/prebuilt/$prebuilt_tag/$prebuilt_target"
if [[ "${OPENWAVE_USE_PREBUILT:-0}" == 1 ]]; then
    if [[ "${OPENWAVE_TARGET_TRIPLE:-$prebuilt_target}" != "$prebuilt_target" ]]; then
        echo "The prebuilt SDK is only available for $prebuilt_target" >&2
        exit 1
    fi
    export OPENWAVE_SDK="$prebuilt_sdk"
fi
if [[ -z "${OPENWAVE_SDK:-}" && -d "$ROOT/out/os-sdk/sysroot" ]]; then export OPENWAVE_SDK="$ROOT/out/os-sdk"; fi

prepare_llvm() {
    if [[ "${OPENWAVE_USE_PREBUILT:-0}" == 1 && "${1:-}" != --source ]]; then
        return 0
    fi
    local source="$ROOT/llvm-project" patch="$ROOT/patches/llvm/openwave-llvm.patch"
    if [[ ! -f "$patch" ]]; then
        echo "Missing OpenWave LLVM patch: $patch" >&2
        return 1
    fi
    if [[ ! -e "$source/.git" ]]; then
        git -C "$ROOT" submodule update --init --depth 1 -- llvm-project
    fi
    if git -C "$source" apply --reverse --check "$patch" 2>/dev/null; then
        echo "OpenWave LLVM patch already applied."
        return 0
    fi
    if ! git -C "$source" apply --check "$patch"; then
        echo "OpenWave LLVM patch conflicts with this checkout; stopping without changing its files." >&2
        return 1
    fi
    git -C "$source" apply --whitespace=nowarn "$patch"
    echo "Applied OpenWave LLVM patch."
}

run_dep() {
    local name="$1" marker="$2"; shift 2
    if [[ -e "$marker" && " ${OPENWAVE_REBUILD:-} " != *" $name "* && " ${OPENWAVE_REBUILD:-} " != *" all "* ]]; then
        echo "[$name] already built ($marker); OPENWAVE_REBUILD=$name rebuilds it"
        return 0
    fi
    echo "[$name] building"
    "$@"
}

fetch_tar() {
    local name="$1" url="$2" sha="$3" archive="$ROOT/third_party/$1.tar.xz"
    if [[ ! -f "$archive" ]]; then curl --fail --location "$url" -o "$archive"; fi
    echo "$sha  $archive" | sha256sum --check
    if [[ ! -d "$ROOT/third_party/$name" ]]; then tar -xf "$archive" -C "$ROOT/third_party"; fi
}

progress_part() {
    [[ -z "${OPENWAVE_PROGRESS:-}" ]] || printf '@@part %s\n' "$1"
}

progress_plan_ninja() {
    [[ -n "${OPENWAVE_PROGRESS:-}" && -f "$2/build.ninja" ]] || return 0
    printf '@@plan %s %s\n' "$1" "$(ninja -C "$2" -n 2>/dev/null | awk '$1 == "@@n" { total = $3 } END { print total + 0 }')"
}

progress_plan_make() {
    local label="$1"; shift
    [[ -n "${OPENWAVE_PROGRESS:-}" ]] || return 0
    printf '@@plan %s %s\n' "$label" "$(make -n "$@" 2>/dev/null | python3 -B "$ROOT/scripts/progress.py" --count)"
}
