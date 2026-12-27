# OpenWave OS

OpenWave OS is built with Clang against glibc. It has a Qt and Wayland shell, SELinux and RPM packaging. GN generates the build and Ninja runs it.

## Build

You need Linux on x86_64, about 30 GB of free disk space for `out/` and several hours for a first build. These host programs are required: `clang++`, `llvm-ar`, `cmake`, `ninja`, `make`, `python3`, `patch`, `git`, `pkg-config`, `tar`, `xz` and `curl`. The disk images also use `meson`, `nasm`, `fakeroot`, `mke2fs`, `debugfs`, `e2fsck`, `rpmbuild` and `flock`. The kernel also uses `bc`, `flex`, `bison`, `perl` and `openssl`.

1. Get the sources:

   ```
   git clone --recurse-submodules https://github.com/OpenWavePhone/openwave-os.git
   cd openwave-os
   python3 scripts/sync-sources.py
   ```

   `sync-sources.py` fetches the pinned third-party sources. With `--check` it reports what is missing without downloading. `llvm-project` is a large submodule and is only used when `openwave_llvm_mode` is `"source"`.

2. Build GN:

   ```
   build/bootstrap-gn.sh
   ```

   This builds the pinned GN from the `build/gn` submodule into `out/gn`.

3. Configure:

   ```
   out/gn/gn gen out/openwave --args='openwave_sysroot_mode="build" openwave_runtime_install_dir="//out/openwave-runtime"'
   ```

   The Clang SDK is taken from `toolchain/`. To download the pinned SDK instead, add `openwave_llvm_mode="prebuilt"` to the arguments.

4. Build the kernel, the system and the disk images:

   ```
   ./build-openwave -C out/openwave -j4 kernel_image disks
   ```

   The kernel is `out/openwave/kernel/install/bzImage`. The images are `out/openwave/disk/system.img` and `out/openwave/disk/userdata.img`. An existing `userdata.img` is kept, and the previous `system.img` is moved to `system.img.previous`. Other targets are `rootfs`, `rpms`, `userspace`, `packaging`, `media`, `keyboard` and `waydroid_bindings`. `ninja -C out/openwave disks` works as well.

   `./build-openwave` scans the sources, runs `gn gen` only when something that feeds GN changed, shows progress in the terminal and writes logs to `out/`. It shows its terminal display when a Ninja with `--frontend_file` is available. `python3 build/frontend/ninja_build.py --fetch` builds one from the pinned Ninja source. Without it the build runs on plain Ninja.

5. Boot the result in QEMU:

   ```
   ./run-openwave --kernel out/openwave/kernel/install/bzImage --image out/openwave/disk/system.img --data-image out/openwave/disk/userdata.img
   ```

   Without `--kernel` it looks for `out/linux/arch/x86/boot/bzImage`, which `bash scripts/steps/kernel.sh` builds.

## What GN does not build yet

- **Browser engine:** it cannot be built in this tree.
- **Runtime base:** the GN root filesystem starts from an existing `rootfs/` directory. Python, NetworkManager, iwd, lxc, Waydroid, firmware and the browser engine come from it. A checkout without `rootfs/` cannot produce a complete image yet.
- **ARM64:** Ocean Browser and Waydroid are not available for it. See "ARM64" in `build/README.md` for how to build it and what has been tested.

## More

- `build/README.md` describes the GN layout, build arguments and compiler modes.
- `build/frontend/README.md` describes the build frontend, its logs and the module convention.
- `build/PARITY.md` lists what GN replaced and what is still open.

See `COPYING` and `COPYING.LESSER` for the license.
