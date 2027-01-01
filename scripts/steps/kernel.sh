#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_kernel() (
    source "$ROOT/env.sh" --build
    prepare_llvm
    local build arch image required OPENWAVE_COMMIT release fragment
    build="$(realpath -m -- "${OPENWAVE_KERNEL_BUILD:-$ROOT/out/linux}")"
    fragment="${OPENWAVE_KERNEL_FRAGMENT:-}"
    if [[ -n "$fragment" ]]; then
        fragment="$(realpath -e -- "$fragment")"
        if [[ "$build" == "$(realpath -m -- "$ROOT/out/linux")" ]]; then
            echo "OPENWAVE_KERNEL_FRAGMENT requires a separate OPENWAVE_KERNEL_BUILD" >&2
            exit 1
        fi
    fi
    case "$OPENWAVE_TARGET_TRIPLE" in
        x86_64-*) arch=x86; image=bzImage ;;
        aarch64-*) arch=arm64; image=Image ;;
        *) echo "Unsupported kernel target: $OPENWAVE_TARGET_TRIPLE" >&2; exit 1 ;;
    esac
    OPENWAVE_COMMIT="$(git -C "$ROOT" rev-parse --short=12 HEAD)"
    export KBUILD_BUILD_USER=build KBUILD_BUILD_HOST=openwave
    export PATH="$OPENWAVE_SDK/bin:$PATH"
    unset PKG_CONFIG_SYSROOT_DIR PKG_CONFIG_LIBDIR PKG_CONFIG_PATH
    export KCONFIG_CONFIG=.config
    local -a kbuild=(make -C "$ROOT/linux" O="$build" ARCH="$arch" LLVM=1
                     LOCALVERSION="-$OPENWAVE_COMMIT" -j "${OPENWAVE_BUILD_JOBS:-4}")

    local patch
    for patch in "$ROOT"/patches/linux/*.patch; do
        if ! git -C "$ROOT/linux" apply --reverse --check "$patch" 2>/dev/null; then
            git -C "$ROOT/linux" apply --check "$patch"
            git -C "$ROOT/linux" apply "$patch"
        fi
    done

    mkdir -p -- "$build"
    cp --remove-destination -- "$ROOT/kernel/kernel.config" "$build/.config"
    if [[ -n "$fragment" ]]; then
        cat -- "$fragment" >> "$build/.config"
    fi
    "${kbuild[@]}" olddefconfig
    if [[ -n "$fragment" ]]; then
        while IFS= read -r required; do
            [[ "$required" == CONFIG_* ]] || continue
            grep -Fxq -- "$required" "$build/.config" || {
                echo "Kernel fragment option was not applied: $required" >&2
                exit 1
            }
        done < "$fragment"
    fi
    for required in SMP UNIX SYSVIPC IPC_NS USER_NS PID_NS NET_NS CGROUPS SECCOMP_FILTER SECURITY_SELINUX SECURITY_LANDLOCK CFG80211 MAC80211 RFKILL RT2800USB INPUT_EVDEV VIRTIO_INPUT VIRTIO_NET VIRTIO_PCI SOUND SND SND_VIRTIO; do
        grep -qx "CONFIG_${required}=y" "$build/.config" || {
            echo "Missing required kernel feature: CONFIG_${required}=y" >&2
            exit 1
        }
    done
    if [[ "$arch" == x86 ]]; then
        while IFS= read -r required; do
            [[ "$required" == CONFIG_* ]] || continue
            grep -Fxq -- "$required" "$build/.config" || {
                echo "Missing Waydroid kernel requirement: $required" >&2
                exit 1
            }
        done < "$ROOT/userspace/waydroid/kernel-requirements.txt"
    fi
    "${kbuild[@]}" "$image"
    release="$("${kbuild[@]}" -s --no-print-directory kernelrelease)"
    if [[ "$release" != *"-openwave-$OPENWAVE_COMMIT" || "$release" != "$(<"$build/include/config/kernel.release")" ]]; then
        echo "Unexpected OpenWave kernel release: $release" >&2
        exit 1
    fi
    printf 'OpenWave kernel release: %s\n' "$release"
)

build_kernel "$@"
