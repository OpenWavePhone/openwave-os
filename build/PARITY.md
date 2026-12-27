# GN parity review (Stage 9, read-only)

Written 2026-12-17. Nothing in the legacy flow was changed or deleted for this review. "Validated" means something was actually run or looked at and the result is stated; "not validated" means it was not.

## Legacy targets (`build.ninja`) against GN

| Legacy target | GN replacement | Status |
| --- | --- | --- |
| `sync`, `check-sources` | none | Not replaced. GN uses the checkouts in `third_party/` as they are and never compares them with `scripts/sources.json` (none of its 66 pins appear in any GN file). `sync-sources.py --check` currently crashes, because `build/gn` is in `.gitmodules` but not yet in `HEAD`. |
| `prebuilt-sdk` | `openwave_llvm_mode = "prebuilt"` | Implemented in Stage 3. The download path was not re-run for this review. |
| `llvm-patch`, `llvm` | `openwave_llvm_mode = "source"` (`//build/llvm`) | Implemented. No real from-source LLVM build was run in this review; it needs hours and approval. The default `installed` mode uses `toolchain/`. |
| `sysroot` | `kernel_headers`, `glibc_headers`, `compiler_rt`, `glibc`, `runtimes` (build mode) | Built, and the resulting sysroot runs the rootfs (the GN image boots). |
| `cross-files` | `//build/cross` | Generated and used by every cross build. |
| `graphics` | `mesa`, `wayland`, `libdrm` (+ scanner) | Built. The assembler's Mesa check passes. You marked GPU rendering as passing in the VM. |
| `base-libs` and its six single steps | `openssl`, `pcre2`, `libxcrypt`, `libffi`, `libpng`, `libjpeg-turbo` | Built. Differences from the old rootfs: `libffi.so.7` is gone (the new build has a newer soname), `libpng` is 16.58 instead of 16.53, `libjpeg.so.8.3.2` is mode 0644 where the old one is 0755 (cause not investigated). |
| `libdbus`, `udev`, `libmnl`, `selinux`, `bubblewrap`, `util-linux`, `busybox`, `systemd` | one package each under `//build/third_party` | Built and part of the booted image. |
| `qt`, `qtwayland` | `qt_host`, `qt` | Built. The apps run in the VM. |
| `audio`, `bluetooth-audio`, `mdns` | `pipewire`, `wireplumber`, `alsa-lib`, `bluez`, `sbc`, `ell`, `avahi`, ... | Built. The pipewire, wireplumber and D-Bus configuration files are identical to the old rootfs. Avahi adds two SSH service files. Audio and Bluetooth behaviour was not compared with production. |
| `packaging` | `rpm`, `libsolv`, `librepo`, `libdnf5`, ... and `//build/packaging` | The 8 system RPMs have the same metadata and file lists as the legacy ones, except one directory mode in `openwave-appdeploy` (0755 here, 0775 in the legacy RPM, which was the group-writable bug). Image installation still uses the legacy host `rpm`. |
| `tzdata` | `//:timezone` | Built. |
| `waydroid-host-deps`, `waydroid-bindings` | `//:waydroid_host`, `//:waydroid_bindings` | Built. No Android session was started in the GN image by me. You ran the Android survey items and passed them. |
| `userspace`, `sdk` | `//:apps`, `//:daemons`, `//:sdk`, `//:userspace_config`, `//:userspace_libs` | Built. `connectivityd` is built as of today. Host unit tests pass. |
| `rootfs` | `//:rootfs` | Built, passes the assembler's checks. Still needs the old `rootfs/` as its base (see "Blockers"). |
| `image`, `disks` | `//:disks` | Images build, pass `e2fsck`, have the same SELinux labels as production for every shared path, and boot under enforcing. |
| `all` | `//:default` / `//:openwave` | Present. |
| `wpe-qt-adapter` | `//:wpe_adapter` | Installed mode only. |
| `kernel` | none | Not replaced. The GN image boots the prebuilt `out/linux` kernel. |
| `browser-engine`, `-deps`, `-media`, `-engine` | none | WPE cannot be built in this tree. GN carries the engine from the old rootfs and builds only the three launcher helpers. |
| `modem` | none | Dropped by your decision. |
| `check-deps` | none | Its job (is each library in the sysroot) is covered by the `provides` checks of the GN packages. |
| `help`, `progress.py` | none | Not needed. |

## Legacy files GN still uses (cannot be retired)

`scripts/assemble-openwave-rootfs.py`, `prepare-openwave-boot.py`, `stage-systemd-rootfs.py`, `validate-systemd-rootfs.py`, `install-rpms.py`, `build-openwave-selinux.py`, `split-rootfs.py`, `image-owners.py`, `openwave-label-ext4.py`, `sdk_info.py` and `scripts/steps/image-functions.sh`, plus the host `rpm` under `out/appdeploy-test/host-rpm`. These hold real logic (ELF checks, labelling, ext4 layout). They stay, and the GN targets are their callers.

## Already broken in the legacy flow

- `scripts/export-openwave-sdk.py` called `build-openwave llvm-patch` and `build-openwave sdk`, which no longer did what it expected. It now runs `ninja -f build.ninja llvm-patch` and builds `userspace/sdk` itself with CMake into the SDK prefix, as the removed `sdk` step did. The CMake part was run into a scratch prefix and installed 17 libraries; the whole exporter was not run, because it rewrites `toolchain/`.
- `scripts/sync-sources.py --check` works again now that `build/gn` is committed.

## Blockers to retiring the legacy flow

1. Done on 2026-12-17: `out/gn-clean` was built from empty shared sysroot, bootstrap and host directories (`disks rpms userspace packaging media keyboard waydroid_bindings`, 123 actions). It stopped once on a missing GN edge (`linux-pam` needs `libxcrypt`, fixed) and finished after resuming. Both images pass `e2fsck -fn`; the rootfs matches the earlier GN rootfs in file list, types, modes and link targets, and 712 of its files differ in content (ELF binaries and bytecode from the different build directory, plus `mesa-build.json`). A dry run of the same targets reports no work to do. The clean images have not been booted.
2. The kernel has no GN target.
3. The GN rootfs still takes content from the old `rootfs/`: Python, NetworkManager, iwd, the WPE engine, lxc and waydroid, firmware. `rootfs/` therefore cannot be deleted.
4. Nothing checks that `third_party/` matches `scripts/sources.json`.
5. aarch64: the programs for an image, except Ocean Browser and Waydroid, are built from source as of 2026-12-24; fonts, settings and other data still come from `rootfs/` (see "ARM64" in `build/README.md`). An image built this way starts in QEMU and runs the bundled apps.
6. Not validated at runtime: real audio, real Wi-Fi, Bluetooth hardware, and the "no cable" and "connecting" Ethernet states.
7. None of the GN work is committed. The tree is untracked except for the staged `build/gn` submodule.

## Stage 9: legacy scripts removed (2026-12-18)

Removed from the working tree, not committed, still in git history: `scripts/bootstrap-sysroot.sh`; `scripts/build-{base-libs,busybox,libdbus-openwave,mesa,network-security-libs,qt-openwave,qtwayland-openwave,systemd,udev-libraries,util-linux-openwave,waydroid-bindings}.sh`; and `scripts/steps/{audio,base-libs,bluetooth-audio,bubblewrap,busybox,check-deps,cross-files,disks,graphics,libdbus,libmnl,mdns,packaging,qt,qtwayland,rootfs,sdk,selinux,sysroot,systemd,tzdata,udev,userspace,util-linux,waydroid-bindings,waydroid-host-deps}.sh`. Nothing in `build/` referenced any of them. `build.ninja` was cut down to the targets without a GN replacement.

Kept, with the reason:

- `scripts/steps/{kernel,browser-engine,modem,wpe-qt-adapter,llvm,llvm-patch,prebuilt-sdk,common,image-functions}.sh`, `scripts/sync-sources.py`, `scripts/progress.py`, `scripts/build-wpe-qt-adapter.sh`: no GN replacement, or the GN replacement was not run (from-source LLVM, prebuilt download).
- `env.sh`: used by the kept steps, by the QA scripts and by the daemon makefiles.
- `scripts/steps/keyboard-deps.sh`: `packaging/packages.json` runs it as the prebuild of `openwave-keyboard` in `scripts/build-rpms.py`.
- `scripts/make-image.sh`: `test-appd.sh` and `test-browser-input.sh` call it, and the `image` target of `build.ninja`.
- `cross/openwave-x86_64.ini`: read by `pack-sdk.py`, `prebuilt-sdk.sh` and the Waydroid package builder.
- `scripts/test-appd.sh` and `scripts/test-browser-input.sh` now build with `./build-openwave -C out/gn-clean userspace rootfs` and use `out/gn-clean/rootfs`. They have not been run.

Still dangling: the READMEs of the Ocean apps, `userspace/daemons`, `userspace/half` and the portal still say `ninja userspace`. The Ocean apps and `daemons` are separate repositories and were not edited.

## `build.ninja` removed (2026-12-20)

The top-level `build.ninja`, `scripts/progress.py`, its test and `scripts/steps/help.txt` are removed. The tables above describe the flow as it was. The targets that were left are now run directly:

| Former target | Now |
| --- | --- |
| `sync` | `python3 scripts/sync-sources.py` |
| `check-sources` | `python3 scripts/sync-sources.py --check` |
| `kernel` | `./build-openwave -C <dir> kernel_image`, which builds into `<dir>/kernel`. `bash scripts/steps/kernel.sh` still builds `out/linux`, the default of `run-openwave` |
| `llvm`, `llvm-patch` | `openwave_llvm_mode = "source"`, or `bash scripts/steps/llvm.sh` and `llvm-patch.sh` |
| `prebuilt-sdk` | `openwave_llvm_mode = "prebuilt"`, or `bash scripts/steps/prebuilt-sdk.sh` |
| `wpe-qt-adapter` | `bash scripts/steps/wpe-qt-adapter.sh` |
| `browser-engine`, `-deps`, `-media`, `-engine` | `bash scripts/steps/browser-engine.sh [deps, media or engine]` |
| `modem` | `bash scripts/steps/modem.sh` |
| `image` | `bash scripts/make-image.sh` |

Run directly, these scripts print their full output and write no `out/logs/<target>.log`.

The top-level `README.md` and `build/README.md` still mention `build.ninja` and have not been changed.
