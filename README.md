# OpenWave OS

OpenWave OS is an independent Linux system for phones. It has its own shell and apps (Qt 6 and QML) on a Wayland compositor, a sandbox for every installed app, and SELinux in enforcing mode. It is built from source with Clang against glibc and libc++. It is not an Android ROM, but it can run Android apps, and work has started on using Android's drivers.

**It is experimental and has not run on a real phone yet.** Help is welcome, see [Where help is needed](#where-help-is-needed).

## What works

| Where | State |
| --- | --- |
| QEMU, x86_64 | Boots with SELinux enforcing. Home screen, app drawer, lock screen, Settings, Files, Photos, Calculator, Unarchiver, Phone and Browser. Android 13 apps through Waydroid |
| QEMU, ARM64 | Boots with SELinux enforcing. The same apps without Browser and Android apps. Sound and Wi-Fi are untested |
| On top of Android 14 in Cuttlefish, x86_64 | The shell, Settings, Files and the keyboard ran through Android's own graphics driver. Sandboxed apps did not start, because Android's kernel lacks what they need. `patches/android14-kernel` adds it, but has only been tested in QEMU |
| A real phone | Nothing yet |

## Where help is needed

1. **Android's display drivers on real hardware.** The shell can draw through libhybris and Android's hardware composer. Starting a phone's composer and allocator services, and giving the shell access to the vendor's files, is not solved. See "What is still missing" in [WAYLAND.md](https://github.com/OpenWavePhone/Ocean/blob/main/WAYLAND.md).
2. **Android 14 in Cuttlefish with the patched kernel.** The kernel needs building with Google's tools and testing. systemd then has to start in its own PID namespace beside Android's init. See [patches/android14-kernel](patches/android14-kernel/README.md).
3. **A first phone.** Advice on a good first device, and on its boot chain, is as useful as code.
4. **Shared GPU buffers.** On Android's drivers, apps still draw in software, because they load Mesa. They would need libhybris and the vendor's libraries inside their sandbox.
5. **Building everything from a fresh clone.** See the next section.

Please open an issue on GitHub before starting something large.

## Build

**A fresh clone cannot build a complete image yet.** The kernel, the libraries, the services and the apps are built from source. The root filesystem still starts from an existing `rootfs/` directory that is not in Git: on x86_64, Python, NetworkManager, iwd, LXC, Waydroid, firmware and the browser engine come from it. ARM64 builds the first three from source, but still takes fonts, settings and other data from `rootfs/`. The steps below have not been run from a fresh clone either, so please report where they fail.

You need Linux on x86_64, about 30 GB of free disk space for `out/` and several hours for a first build. These host programs are required: `clang++`, `llvm-ar`, `cmake`, `ninja`, `make`, `python3`, `patch`, `git`, `pkg-config`, `tar`, `xz` and `curl`. The disk images also use `meson` (1.3 or newer), `nasm`, `fakeroot`, `mke2fs`, `debugfs`, `e2fsck`, `rpmbuild` and `flock`. The kernel also uses `bc`, `flex`, `bison`, `perl` and `openssl`.

1. Get the sources:

   ```
   git clone --recurse-submodules https://github.com/OpenWavePhone/openwave-os.git
   cd openwave-os
   scripts/openwave-tool sync-sources
   ```

   It fetches the pinned third-party sources. With `--check` it reports what is missing without downloading. The `linux` and `llvm-project` submodules are large. `llvm-project` is needed for the C++ runtime, and for the compiler when `openwave_llvm_mode` is `"source"`.

2. Build GN:

   ```
   build/bootstrap-gn.sh
   ```

   This builds the pinned GN from the `build/gn` submodule into `out/gn`.

3. Configure:

   ```
   out/gn/gn gen out/openwave --args='openwave_llvm_mode="prebuilt" openwave_sysroot_mode="build" openwave_runtime_install_dir="//out/openwave-runtime"'
   ```

   This downloads the pinned compiler. Leave out `openwave_llvm_mode` to use one in `toolchain/`.

4. Build the kernel and the apps:

   ```
   ./build-openwave -C out/openwave -j4 kernel_image userspace
   ```

   With a `rootfs/`, the target `disks` builds the images too: `out/openwave/disk/system.img` and `out/openwave/disk/userdata.img`. An existing `userdata.img` is kept, and the previous `system.img` is moved to `system.img.previous`. Other targets are `rootfs`, `rpms`, `packaging`, `media`, `keyboard` and `waydroid_bindings`.

   `./build-openwave` runs `gn gen` when needed, shows progress in the terminal and writes logs to `out/`. Plain `ninja -C out/openwave userspace` works as well.

5. Boot the images in QEMU:

   ```
   ./run-openwave --kernel out/openwave/kernel/install/bzImage --image out/openwave/disk/system.img --data-image out/openwave/disk/userdata.img
   ```

For ARM64, see "ARM64" in [build/README.md](build/README.md#arm64). There, `./run-openwave` starts TestScreen, a virtual phone with calls, texts, mobile data and rotation: [platform/testscreen/README.md](platform/testscreen/README.md).

## Find your way around

| Folder | What it is |
| --- | --- |
| `OceanLauncher/` | The shell, which comes with phoc as its compositor, and the apps, each in its own repository |
| `userspace/daemons` | System services: `appd` starts and sandboxes apps, `permissiond` and `promptd` handle permissions, and others handle sound, networks, power and logs |
| `userspace/sdk` | Libraries for apps |
| `userspace/security/selinux` | The SELinux policy |
| `userspace/appdeploy`, `userspace/packer` | Installing and packing apps |
| `userspace/systemd`, `config`, `packaging` | Service units, configuration and RPM packages |
| `userspace/waydroid` | Android apps through Waydroid. The build scripts are in [android-support](https://github.com/OpenWavePhone/android-support) |
| `platform/testscreen` | TestScreen, the virtual phone for testing OpenWave on an ARM64 computer, with the source of crosvm |
| `build/` | The GN build |
| `kernel/` | OpenWave's settings for the Linux kernel |
| `patches/` | Changes to other projects, such as LLVM, Mesa, libhybris and Android's kernel |
| `linux`, `glibc`, `llvm-project` | Upstream sources, as submodules |

HALF, the service that will give OpenWave one interface to phone hardware, is developed separately and is not public yet.

More about the build: [build/README.md](build/README.md) covers its layout and options, [build/frontend/README.md](build/frontend/README.md) covers `build-openwave`, and [build/PARITY.md](build/PARITY.md) lists what is still open.

## How AI is used

OpenWave is a big project for one person, and I couldn't do all of it alone. I use AI tools, including Codex and Claude, for code, debugging and documentation. I decide what OpenWave is and how it is designed. If something looks wrong or strange, please open an issue.

## License

LGPL version 3 with an attribution requirement. See `NOTICE`, `COPYING.LESSER` and `COPYING`. Third-party parts keep their own licenses.
