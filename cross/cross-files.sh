#!/bin/bash
# cross-files.sh: tells CMake and Meson how to compile for the phone. It writes openwave-ARCH.cmake and openwave-ARCH.ini
# into the cmake folder of an SDK. The SDK has a copy of this script: start that one after the SDK was moved.
set -Eeuo pipefail

usage()
{
    cat <<END
Usage: cross-files.sh [--sdk FOLDER] [--target TRIPLE] [--staging-sdk FOLDER]
  --sdk          the SDK (default: the one that this script is in, or toolchain/ of the repository)
  --target       default: x86_64-unknown-openwave
  --staging-sdk  check and write here; the folder is moved to --sdk later
The GN build gives all paths instead: --sdk --target --sysroot --cmake-file --meson-file --stamp --depfile
END
}

declare -A option
while (($#)); do
    case $1 in
    --help | -h) usage; exit ;;
    --*=*) word=${1%%=*} value=${1#*=} ;;
    --*) word=$1 value=${2:?"$1 needs a value"}; shift ;;
    *) usage >&2; exit 2 ;;
    esac
    shift
    case $word in
    --sdk | --target | --staging-sdk | --sysroot | --cmake-file | --meson-file | --stamp | --depfile) option[${word#--}]=$value ;;
    *) usage >&2; exit 2 ;;
    esac
done

fail()
{
    echo "ERROR: $*" >&2
    exit 1
}

# Nothing is compiled again if the text is still the same.
write()
{
    mkdir -p "$(dirname "$1")"
    cat > "$1.partial"
    if cmp -s "$1.partial" "$1"; then rm "$1.partial"; else mv "$1.partial" "$1"; fi
}

meson_file()
{
    cat <<END
[binaries]
c = ['$sdk/bin/clang', '--target=$target', '--sysroot=$sysroot']
cpp = ['$sdk/bin/clang++', '--target=$target', '--sysroot=$sysroot']
ar = '$sdk/bin/llvm-ar'
strip = '$sdk/bin/llvm-strip'
nm = '$sdk/bin/llvm-nm'
objcopy = '$sdk/bin/llvm-objcopy'
readelf = '$sdk/bin/llvm-readelf'
ld = '$sdk/bin/ld.lld'
pkg-config = 'pkg-config'

[host_machine]
system = 'linux'
cpu_family = '$arch'
cpu = '$arch'
endian = 'little'

[properties]
sys_root = '$sysroot'
pkg_config_libdir = ['$sysroot/usr/lib64/pkgconfig', '$sysroot/usr/lib/pkgconfig', '$sysroot/usr/share/pkgconfig']
needs_exe_wrapper = true

[built-in options]
pkg_config_path = []
END
}

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
template=$here/sdk-toolchain.cmake.in
target=${option[target]:-x86_64-unknown-openwave}
arch=${target%%-*}
[[ $arch == x86_64 || $arch == aarch64 ]] || fail "unsupported architecture $arch"

if [[ -n ${option[cmake-file]:-} ]]; then
    sdk=${option[sdk]:?} sysroot=${option[sysroot]:?}
    sed -e "s|@TRIPLE@|$target|g; s|@PROCESSOR@|$arch|g" -e "s|^get_filename_component(OPENWAVE_SDK .*|set(OPENWAVE_SDK \"$sdk\")|" \
        -e "s|^set(CMAKE_SYSROOT .*|set(CMAKE_SYSROOT \"$sysroot\")|" "$template" | write "${option[cmake-file]}"
    meson_file | write "${option[meson-file]:?}"
    echo "${option[stamp]:?}: $template" | write "${option[depfile]:?}"
    echo "$target $sdk $sysroot" | write "${option[stamp]}"
    exit
fi

[[ -f $template ]] && sdk=${here%/*}/toolchain || sdk=${here%/*}
sdk=$(realpath -m "${option[sdk]:-$sdk}") sysroot=$sdk/sysroot/$target
tree=${option[staging-sdk]:-$sdk}
[[ -d $tree/sysroot/$target/usr/include ]] || fail "target headers missing: $sysroot/usr/include; bootstrap the sysroot first"
for program in clang clang++ llvm-ar ld.lld; do
    [[ -f $tree/bin/$program ]] || fail "compiler tool missing: $sdk/bin/$program; build LLVM first"
done
meson_file | write "$tree/cmake/openwave-$arch.ini"
echo "Meson: $tree/cmake/openwave-$arch.ini"
# The CMake file finds the SDK by itself, so it stays right when the SDK is moved.
[[ ! -f $template ]] || sed "s|@TRIPLE@|$target|g; s|@PROCESSOR@|$arch|g" "$template" | write "$tree/cmake/openwave-$arch.cmake"
echo "CMake: $tree/cmake/openwave-$arch.cmake"
