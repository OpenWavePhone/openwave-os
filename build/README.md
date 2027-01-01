# OpenWave GN build

GN generates the Ninja files. GN replaced an older build made of shell scripts and a hand-written `build.ninja`, called the *legacy* build below. Its scripts are in git history. `build/PARITY.md` lists what still runs outside GN.

## Use

```
build/bootstrap-gn.sh                      # builds the pinned GN (build/gn submodule) into out/gn
out/gn/gn gen out/openwave-x86_64
ninja -C out/openwave-x86_64
```

`./build-openwave -C out/openwave-x86_64 -j8` runs the same build through the OpenWave frontend: source and repository discovery, `gn gen` only when something that feeds GN changed, a Soong-style terminal display and logs under `out/`. See `build/frontend/README.md`. The plain `gn` and `ninja` commands above keep working.

`gn` is built with the host `clang++` and `llvm-ar` (`CXX`, `AR` and `LD` override them). The fork's own `gen.py` would otherwise download a toolchain with `cipd`.

## Layout

| Path | Purpose |
| --- | --- |
| `.gn`, `BUILD.gn` | GN root; `//:openwave` is the default group |
| `build/BUILDCONFIG.gn`, `build/args.gni` | target arch and triple, default toolchain, build arguments |
| `build/toolchain/` | `host`, `openwave_x86_64` and `openwave_aarch64` toolchains. The target toolchains depend on `//build/llvm:llvm` and `//build/host:tools` (toolchain `deps`) |
| `build/llvm/` | stage-0 compiler: `llvm` verifies the SDK (and, per `openwave_llvm_mode`, first runs `prebuilt` or `patch` + `build`) |
| `build/host/` | `tools` checks the host programs (required and optional) |
| `build/sysroot/` | target sysroot: `sysroot` verifies it (`openwave_sysroot_mode = "installed"`) or builds it from source (`"build"`) |
| `build/cross/` | `files` writes `cross/openwave-<arch>.{cmake,ini}` for the chosen SDK and sysroot; `external_cmake` and `external_meson` use them by default |
| `build/pools/` | `heavy` (LLVM, Qt, WebKit; `openwave_heavy_jobs`) and `image` pools |
| `build/config/` | compiler, optimisation, warning and RPATH configs |
| `build/templates/` | `external_cmake`, `external_meson`, `external_autotools`, `external_make`, `fetch_source`, `patched_source` |
| `scripts/tool/` | the steps that read, compare or merge files: one C++ program, started as `scripts/openwave-tool COMMAND` |
| `build/tools/` | the steps that mostly start other programs: shell scripts |
| `build/tests/` | toy projects, a native `executable`, and the tests of the shell scripts |

Build arguments (`gn args out/openwave-x86_64`): `openwave_sdk`, `openwave_sysroot`, `openwave_jobs`, `openwave_heavy_jobs`, `openwave_prefix`, and for the compiler `openwave_llvm_mode`, `openwave_llvm_targets`, `openwave_llvm_source`, `openwave_llvm_build_dir`, `openwave_llvm_apply_patch`, `openwave_llvm_prebuilt_tag`, `openwave_host_cc`, `openwave_host_cxx`.

## Compiler modes (`openwave_llvm_mode`)

- `installed` (default): use the SDK in `//toolchain` (or `openwave_sdk`). `//build/llvm:llvm` only verifies it: all LLVM tools exist, the compiler knows `<arch>-unknown-openwave` (the OpenWave patch), the backend for the target arch is registered, and the compiler runtime files are reported. Nothing is built.
- `prebuilt`: downloads the pinned `OpenWavePhone/toolchain-prebuilt` tarball (sha256 checked, same cache and `.archive-sha256` marker as the legacy step) into `out/prebuilt/<tag>/<triple>`, then verifies it.
- `source`: checks or applies `patches/llvm/openwave-llvm.patch` to `llvm-project`, configures LLVM once (CMake, Ninja, `clang;lld`, `openwave_llvm_targets`), builds in the `heavy` pool and installs into the SDK prefix, then verifies. `ninja` on the default group never starts this unless the mode is `source`.

A toolchain change reruns the external packages (they list the `llvm.stage0` stamp and the cross files as inputs). Compiled objects of native GN targets are not rebuilt on a compiler change, which is a GN limitation.

## External builds

`external_build` (and the four wrappers) runs configure, build, install into a private `DESTDIR`, then merges the result into one shared sysroot and writes `manifests/<name>.json` (path, size, mode, sha256 of every installed entry).

- Another package owning the same path with different content fails the build unless `allow_overwrite = true`.
- Files a package stops installing are removed from the sysroot.
- Source trees are never modified. `make` packages (and `copy_source = true`) build in a copy under `external/<name>/src`; `patched_source` patches a copy under `sources/<name>`.
- The depfile lists every file of the source tree (`depfile_mode = "walk"`), so editing a source reruns the action. GN sets `restat`, and the driver rewrites manifest and stamp only when their content changes, so dependants do not rerun after a no-op.
- `package_deps` orders packages and adds their manifests as inputs; `deps` orders anything else.
- `heavy = true` puts the action in the `heavy` pool.

## Open items for later stages

- The sysroot defaults to `//toolchain/sysroot/<triple>` until Stage 4 builds one under the build directory. The tests install into `test-install/` instead, never into `toolchain/`.
- `openwave_aarch64`: see "ARM64" below for what has been built.
- Depfile `walk` mode is expensive for very large trees (Qt); use `depfile_mode = "none"` plus explicit `inputs` there.

## Tests

```
scripts/openwave-tool check          # the C++ steps in scripts/tool and the display in build/frontend
build/tests/test-steps.sh            # the shell steps in build/tools
build/tests/test-folders.sh          # two build folders don't share anything
scripts/tests/test-run-openwave.sh   # what ./run-openwave would start
out/gn/gn gen out/openwave-x86_64 && ninja -C out/openwave-x86_64
```

## Sysroot (`openwave_sysroot_mode`)

- `installed` (default): `//build/sysroot:sysroot` checks `//toolchain/sysroot/<triple>`: headers, glibc, CRT objects, libc++, libc++abi, libunwind, a real `gnu/stubs.h`, and compiles and links a C and a C++ program (not executed) for the right interpreter. Every target of the openwave toolchains waits for it.
- `build`: builds the sysroot from source into `//out/openwave-sysroot/<triple>` (the one shared sysroot; `openwave_sysroot` overrides it). Order:
  1. `glibc_source`: copy of `//glibc` with `patches/glibc/0001-openwave-makeconfig.patch` (no script in the legacy flow applies that patch).
  2. `kernel_headers_bootstrap` and `kernel_headers`: `make headers_install` with `O=` (the Linux tree is not touched), into the bootstrap root and the sysroot.
  3. `glibc_headers`: `install-headers` into the bootstrap root `//out/openwave-sysroot-bootstrap/<triple>`, plus a placeholder `gnu/stubs.h` that exists only there. The bootstrap root is separate so the placeholder can never end up in the sysroot.
  4. `compiler_rt` (`COMPILER_RT_BAREMETAL_BUILD=ON`, which makes the archive match the shipped one): builtins and CRT (`clang_rt.crtbegin.o`, `clang_rt.crtend.o`) with `LLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON`, installed into the clang resource directory `<sdk>/lib/clang/<openwave_clang_version>/lib/<triple>`. **This writes into the SDK**, as the legacy bootstrap does; `openwave_runtime_install_dir` redirects the install (for comparing against the SDK without touching it).
  5. `glibc` (heavy pool): built with the bootstrap root as compiler sysroot, installed into the sysroot.
  6. `runtimes` (heavy pool): libunwind, libc++abi and libc++ from `//llvm-project/runtimes`, installed into the sysroot under `/usr`. The `*_HAS_ATOMIC_LIB`, `*_HAS_PTHREAD_LIB`, `*_HAS_RT_LIB` and `*_HAS_DL_LIB` checks are forced off because `check_library_exists` is meaningless with `CMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY` (it made libc++ link `-latomic`).
  7. `sysroot`: the same verification as in installed mode.
- Manifests are kept per root: `manifests/bootstrap`, `manifests/resource`, `manifests/sysroot`.

`external_build` also accepts `in_place`, `no_build`, `install_target`, `destdir_variable`, `depfile_roots`, `create_if_missing` and the placeholders `@DESTDIR@`, `@WORK@`, `@SOURCE@` and `@BUILD@` (the `config.guess` triplet) in arguments. Builds run with the inherited compiler variables (`CC`, `CFLAGS`, `PKG_CONFIG_*`, ...) removed.

## ARM64

```
out/gn/gn gen out/openwave-aarch64 --args='target_cpu="arm64" openwave_sysroot_mode="build" openwave_sdk="/path/to/sdk"'
ninja -C out/openwave-aarch64 base_libs
```

- The target is `aarch64-unknown-openwave` and its loader is `/lib/ld-linux-aarch64.so.1`. The compiler needs `patches/llvm/openwave-llvm.patch` and the `AArch64` backend. `openwave_llvm_targets` is empty by default, which means the backend of `target_cpu`; name both (`"X86;AArch64"`) for one compiler that serves both.
- There is no prebuilt ARM64 SDK, so use `openwave_sysroot_mode = "build"` with your own compiler. Building the runtime writes the ARM64 files into the SDK at `openwave_sdk`.
- On an ARM64 computer the kernel's compiler, kernel.org LLVM 21.1.8 for `linux-aarch64`, is fetched like the x86_64 one.
- The kernel adds `kernel/fragments/arm64.config`, for ARM virtual machines.
- `openwave_build_base_services` (on for every target except x86_64) builds NetworkManager, libndp, iwd and Python from `third_party/`. The x86_64 build keeps taking them from `//rootfs` and the SDK. NetworkManager's options match the shipped 1.50.0.
- `//rootfs` holds x86_64 programs. When the target is another processor, `scripts/openwave-tool assemble-rootfs` takes only its processor-independent files, and lists what it left out in the report under `unavailable_base_files` and `unavailable_bundles`.
- Not available for ARM64: Ocean Browser (its engine has no recipe, so the whole app is left out), lxc/Waydroid, and ModemManager's plugins.
- Packaging runs the target's own `rpmbuild`, so build the packages on a computer with the target's processor.
- On an ARM64 computer, `./run-openwave` starts the images from the build folder in TestScreen, a virtual phone with a menu for calls, texts, mobile data and rotation: see [platform/testscreen/README.md](../platform/testscreen/README.md).
- `./run-openwave --runner qemu` starts them in plain QEMU instead, which can also pass on USB adapters; on another processor, use `--arch aarch64`. It uses the `virt` machine. Without a VirGL display device in QEMU, the guest renders in software. The boot tests are still x86-only.

Built on an ARM64 computer on 2026-12-24: the compiler, glibc 2.44, libc++, `base_libs`, `graphics_libs`, `system_libs`, `android_display` (Qt 6.10.3, libhybris, the `hwcomposer` plugin) and the kernel. A QML window renders in software there, and the plugin loads. The kernel starts in QEMU's `virt` machine under KVM with a C++ program from this toolchain as its first process; SELinux, Landlock, Binder, `/dev/dma_heap/system`, virtio disk, display and touch input are there. OpenWave's SELinux policy was not loaded in that test. The shell, Settings, Phone, Photos, Calculator and Unarchiver are built, and the shell passes the 13 tests in `OceanLauncher/OceanLauncher/tests/wayland-session` natively. All of `userspace`, `system_stage`, `rootfs_stage` and the 8 `rpms` are built too; NetworkManager, iwd and Python start natively.

The complete image (`disks`) was built and started on the same day with `openwave_android_display = false`, KVM, 1.6 GB of memory and SELinux enforcing. The home screen, Calculator, Settings, Files, Gallery and Phone open through appd and take pointer input. Drawing is in software, so an app takes 15 to 30 seconds to open, and 1.6 GB holds the shell and two apps; with three the kernel kills the shell, which then restarts. Not tested: sound, Wi-Fi, a phone, Unarchiver.

With the host's GPU (`virtio-gpu-gl-pci`, VirGL) the same image opens each of those apps in about one second and holds all five in 1.6 GB. On Debian and Ubuntu that needs `qemu-system-modules-opengl` besides `qemu-system-arm`; without it `run-openwave` falls back to the 2D `virtio-gpu-pci`. QEMU's `screendump` cannot read a screen drawn by the GPU; use VNC.

Image notes for an ARM64 computer:

- `openwave-tool install-rpms` needs a host `rpm`; set `OPENWAVE_HOST_RPM`. The `rpm` in the target sysroot runs there through its own loader. `patchelf` is needed too.
- In a user namespace that maps a single user, set `FAKEROOTDONTTRYCHOWN=1`.
- Use `openwave_android_display = true` only for images that run on Android hardware: the shell then refuses any other display.
- Add `openwave_android_container = true` when Android's composer runs in HALF's container. The shell then starts and stops with `openwave-halium.service`, and the image gets the empty folders that Android's are mounted on. oFono uses the radio service in the same container; its settings are in `config/telephony`.

## Third-party packages (`//build/third_party`)

- One `BUILD.gn` per package, using `sysroot_package` (`build/templates/package.gni`). In `build` mode it is an `external_build` that installs into the shared sysroot with a manifest. In `installed` mode it only checks that the `provides` paths exist in the SDK sysroot (stamp `stamps/<name>.installed`).
- `build/third_party/target.gni` has `openwave_target_env` (compiler, tools and `PKG_CONFIG_*` for the target) and `openwave_autotools_args` (`--host`, `--libdir=/usr/lib64`).
- Group `//build/third_party:base_libs` (also `//:base_libs`): zlib, libffi (pinned 3.5.2 release tarball, sha256-checked, cached in `//out/downloads`), pcre2, libxcrypt, openssl, libpng, libjpeg-turbo.
- Versions come from the checked-out sources, so they can be newer than the prebuilt SDK sysroot (libpng 1.6.58 against 1.6.53, libffi 3.5.2 against 3.3 in the SDK; the rootfs ships both libffi.so.7 and .so.8).
- Depfile paths are escaped (`#`, space, `$`) because glibc's tree has files named like `filelist#C`; unescaped, ninja saw missing inputs and reran the action on every invocation.

### Graphics and system libraries

- `//:graphics_libs`: expat (cmake), libdrm 2.4.134 (meson, all vendor drivers off), wayland 1.24 libraries (meson, `-Dscanner=false`) and Mesa (meson, patched copy of `//third_party/mesa` with `patches/mesa/*.patch`, virgl + softpipe, Wayland platform, heavy pool).
- Wayland and Mesa need a *build-machine* `wayland-scanner`. `//build/host/wayland_scanner` builds it with the host compiler into the shared host root `//out/openwave-host` (`relocatable = true`: the prefix is the real install path, so its `.pc` file is correct), and the target packages find it through `PKG_CONFIG_PATH`, which the build driver also passes as `PKG_CONFIG_PATH_FOR_BUILD`, the only name meson reads for build-machine lookups in a cross build. It is only built in `build` mode.
- `//:system_libs`: glib 2.86.3 (from the GStreamer subproject tree, the version the SDK carries; `third_party/glib` is 2.82.5), libdbus (client library only, as in the legacy script), eudev (libudev only), libgudev 238 (patched copy), libsepol and libselinux 3.11 (make, same variables as the legacy script).
- Not part of this group: the SELinux policy, which `//:selinux` compiles, and `usr/share/openwave/build/mesa.json`, the record that `openwave-tool assemble-rootfs` verifies (Stage 7).
- `patched_source` takes `autoreconf = "<subdirectory>"` for sources without a `configure` script (libhybris). It runs in the patched copy and needs `autoconf`, `automake` and `libtool` on the build computer.
- `//:android_display` (only in `build` mode, in the image only with `openwave_android_display = true`): android-headers, libhybris and the `hwcomposer` Qt plugin. libhybris stays in `/usr/lib64/hybris`, because its `libEGL.so.1` and `libGLESv2.so.2` have the names of Mesa's. See `OceanLauncher/OceanLauncher/WAYLAND.md`.
- `//:phoc` (only in `build` mode; in the image unless `openwave_phoc = false` or `openwave_android_display = true`): [phoc](https://gitlab.gnome.org/World/Phosh/phoc) 0.59 with wlroots inside, and the nine libraries that only it needs (cairo, gmobile, json-glib, libdisplay-info, libevdev, libinput, libseat, mtdev, pixman). phoc is a part of Ocean, so all of it goes into the shell's folder of the image. In the sysroot it stays in `/usr/phoc`, because Qt, Mesa and GStreamer turn features on when they find some of the libraries. The service and the settings come from `OceanLauncher/OceanLauncher/phoc`. See `OceanLauncher/OceanLauncher/WAYLAND.md`.
- `patched_source` copies the tree without `.git`, undoes patches that are already in it (top-down, by reverse dry run) and applies the whole list in order. `third_party/mesa` already has the patches applied in place by the legacy script; the GN copy therefore ends up identical either way, and `third_party/` is never modified.
- `//build/host/glib` builds a native glib into `//out/openwave-host/glib` (`glib-mkenums`, `glib-genmarshal`, `gdbus-codegen`, `glib-compile-resources`); cross builds that need those tools or a native `glib-2.0` take `openwave_host_glib_env` (`PATH` and `PKG_CONFIG_PATH`). `@PATH@` in an `env` entry expands to the inherited `PATH`.
- Dangling symlinks in a source tree (Mesa has one in `.github`) are left out of depfiles, because ninja treats a missing depfile input as always dirty.

### Qt

- `//build/host/qt_source` copies only `cmake`, `qtbase`, `qtshadertools`, `qtdeclarative`, `qtwayland` and the top-level files of `third_party/qt-everywhere-src-6.10.3` (0.7 GB instead of 6 GB) and applies `patches/qt/*.patch` (`patched_source` option `include`). `third_party/` stays as it is.
- `//build/host/qt:qt_host` (heavy pool): native Qt tools, installed into `//out/openwave-host/qt` (not into `toolchain/` as the legacy script does), configured with `FEATURE_qtwaylandscanner=ON` so `qtwaylandscanner` is built in the same pass (the legacy flow reconfigures and rebuilds for it).
- `//build/third_party:qt` (heavy pool): the cross build of the same modules plus `qtwayland` in one configuration: `eglfs`/`gbm`/`kms`, OpenGL ES 2, no xcb, QtWayland client and server, xkbcommon. It calls `cmake` directly with the `-D` equivalents of the `configure` flags, through a generated toolchain wrapper (`cross/qt-target-toolchain.cmake`) that adds `QT_HOST_PATH`. Installed mode only checks the SDK sysroot.
- Module list: `qtbase`, `qtshadertools`, `qtlanguageserver`, `qtsvg`, `qtimageformats`, `qtdeclarative` (+ `qtwayland` on the target). The legacy script passes `-submodules`, which pulls in the optional dependencies from `dependencies.yaml`; calling `cmake` directly with `QT_BUILD_SUBMODULES` does not, so they are listed. Without `qtsvg` the `quick_vectorimage` feature, the QtSvg libraries and the Wayland `adwaita` decoration are silently off, and without `qtimageformats` the webp/tiff/tga plugins are missing. Both builds were compared with the SDK's Qt: identical library and plugin lists, identical `QT_FEATURE_*` values.
- `-DFEATURE_dbus_linked=OFF` is set explicitly: calling `cmake` directly gives `dbus_linked 1`, the legacy `configure` gives Qt's runtime-loaded D-Bus (the SDK has `-1`).
- `keep_build = true` (both Qt builds): when the configuration changes the build directory is kept and reconfigured in place, but computed `FEATURE_*`/`QT_FEATURE_*` cache entries that were not passed explicitly are dropped first (Qt stores auto-detected results as if the user had set them, so a changed module list would otherwise keep the old results).
- Cost: a full host build is about 5600 steps and a target build about 5800 (roughly 90 minutes each with 4 jobs); the two build trees are 16 GB and 9 GB.

### Audio, Bluetooth and mDNS

- `//:audio` = alsa-lib, pipewire, wireplumber; `//:bluetooth` = ell, sbc, bluez (library, daemon and udev rules, as the legacy configure line); `//:mdns` = libdaemon, avahi.
- PipeWire is built once with the BlueZ plugin. The legacy flow builds it twice (`audio.sh` without BlueZ, `bluetooth-audio.sh` with it); the four `pipewire-1.4.9-*.patch` files are applied to a copy (`pipewire_source`), in the legacy order.
- `-Davahi=disabled` is explicit: PipeWire turns on its zeroconf, RAOP discover, RTP session and Snapcast modules as soon as Avahi is in the sysroot, so without it the result would depend on build order. The legacy SDK was built without them.
- WirePlumber and PipeWire take `openwave_host_glib_env`, because `gdbus-codegen` and `glib-compile-resources` have to run on the build machine and the host has no glib development files.
- libdaemon and Avahi are not in the SDK sysroot, so in installed mode their `provides` list is empty and only build mode checks their files.
- Not done here: the config files and users that the legacy `mdns.sh`/`bluetooth-audio.sh` write (`avahi-daemon.conf`, the `avahi` entries in the rootfs `passwd`/`group`, the removal of `ssh.service`/`sftp-ssh.service`, `10-openwave-wireplumber.conf`). `userspace/CMakeLists.txt` already installs the config files, and the user entries and removals belong to rootfs assembly (Stage 7).
- The legacy `audio.sh` also runs the Mesa and kernel steps; those stay their own targets.

### Base system (`//:system_runtime_libs`, `//:system_stage`)

- `//:system_runtime_libs` (sysroot packages): libmnl, libseccomp, libcap (make, only the `libcap` subdirectory, `FAKEROOT=@DESTDIR@`), zstd and xz (CMake, `lib64`), util-linux libraries (libmount/libblkid/libuuid, no programs), Linux-PAM, bubblewrap (patched copy with `cross/bubblewrap/root-label.patch`). All of them are in the SDK sysroot, so installed mode verifies them there; vs the SDK every non-binary file is identical.
- `//:system_stage` (runtime programs that are not part of the SDK sysroot, `stage_package` template): systemd, the systemd-enabled `dbus-daemon`, util-linux `mount`/`umount` and BusyBox. Each is installed into its own private root, `<build dir>/stage/<name>`, and has a manifest under `manifests/stage`. Rootfs assembly (Stage 7) reads these. In installed mode the targets are empty groups, because the SDK does not contain them; build mode (`openwave_sysroot_mode="build"`) is needed.
- systemd 262.2 uses the legacy `meson setup` arguments, lives in the `heavy` pool and depends on libcap, libselinux, libseccomp, util-linux libraries, PAM, libxcrypt, pcre2, xz, zstd, zlib and libdbus. Its private libraries are in `usr/lib64/systemd` (not on the default library path).
- `dbus_systemd` is a second build of dbus 1.16.2 with systemd activation. Meson gets an extra cross file and a stub `libsystemd.pc` (written at `gn gen` time under `external/dbus_systemd_cross`) and compiler/linker flags that point into the systemd stage.
- util-linux `mount`: `make install` runs `chown root` and `chmod 4755` on `mount`/`umount`, which fails for a normal user, so only `install-binPROGRAMS install-usrbin_execPROGRAMS install-usrlib_execLTLIBRARIES` are run. The setuid bit stays a job for image assembly.
- BusyBox: `busybox_raw` builds in a copy of the source with `userspace/boot/busybox.config` copied to `.config` (driver option `--seed`, GN `seeds`), installs the full applet set into `stage/busybox-raw`; the `busybox` action (`build/tools/busybox.sh`) builds `stage/busybox` with the program, `sh` and the 35 curated applets as symlinks (as `build-busybox.sh` does) and checks the ELF machine.
- The driver now runs every command with stdin closed (BusyBox's kconfig would otherwise wait for input).
- Not converted: `install-rootfs`/`stage-rootfs` modes of the legacy scripts (they write into `rootfs/`; Stage 7), the legacy `--check` and the BusyBox `check_config` guard against enabling `mount`/`umount`.

### Packaging stack (`//:packaging`)

- Packages: popt, libarchive, lua, file (libmagic), curl, fmt, json-c, toml11, sqlite3, libxml2, rpm, libsolv, librepo and libdnf5, in the order of the legacy `packaging.sh`. All are in the SDK sysroot, so installed mode verifies them there. The legacy `check-deps.sh` lists libxml2 and sqlite3 as "no source in third_party"; both are in `third_party/gstreamer/subprojects` (libxml2 2.15.2 and the sqlite 3.51.1 amalgamation with its meson wrap files), the same versions as the SDK, and are built from there with meson.
- `rpm`, `libdnf5` and `lua` use patched or copied sources (`cross/rpm/cmake-fixes.patch`, `cross/libdnf5/libcxx-compat.patch`) without touching `third_party/`.
- `rpm` needs the CMake generator `Unix Makefiles` (`generator = "Unix Makefiles"`): with Ninja its generated `build.ninja` has two rules for `tools/rpmverify`. A non-Ninja generator is built and installed with `cmake --build` / `cmake --install`.
- `lua` has no install step that matches the sysroot layout (`liblua5.4.a`, `include/lua5.4`, a pkg-config file): `skip_install = true` plus `install_files` (`source=destination`) copy those, and the `.pc` file is written by `write_file` at `gn gen` time.
- `file` needs a build-machine `file` to compile the magic database: `//build/host/file` builds it into `//out/openwave-host/file`, and the target build passes it as `FILE_COMPILE`. `remove_files = [ "usr/bin/file" ]` drops the target `file` program, as the legacy script does.
- New generic options of the external build driver: `generator`, `skip_install`, `install_files`, `remove_files`, `seeds` (the last one was added for BusyBox).
- Compared with the SDK sysroot: all non-binary files are identical except the curl man pages (they carry the build date) and files that contain the sysroot path (`CURLConfig.cmake`, `rpm-targets.cmake`).
- The configure signature of a package includes the generator only when it is not Ninja. Adding it unconditionally changes every signature, and the driver then deletes and rebuilds every build directory.

### Media, time zones, keyboard and Waydroid bindings

- `//:media`: dav1d (meson), libavif (CMake, dav1d as system codec, no libyuv, no apps), libvpx (own `configure`, `--target=x86_64-linux-gcc`, shared) and GStreamer. dav1d and libvpx need `nasm`, which `//build/host/nasm` builds from the local `third_party/nasm-3.02.tar.xz` (extracted pristine by `fetch_source`; only the `nasm` program is built, because parallel `make` races on `libdis.a`).
- GStreamer is one meson build of `//third_party/gstreamer` with all its subprojects (FFmpeg, libnice, orc, libsoup, libpsl, nghttp2 and the others the legacy script used). The plugin option list is computed at `gn gen` by `build/tools/meson-options.sh`, which disables every `auto` feature option of base, good and bad except the legacy ones. libsoup's `tls_check` runs a test program, which is impossible in a cross build, so it is passed as `-Dlibsoup:tls_check=false`. FFmpeg's `lzma` is disabled (`-DFFmpeg:lzma=disabled`), because libavcodec otherwise links xz whenever xz is already in the sysroot. The two header files gst-plugins-base's `gl-headers` subproject installs (`KHR/khrplatform.h`, `GL/glext.h`) are removed so that mesa stays their owner, as in the SDK. Compared with the SDK, all non-binary files are identical except `libsoup-3.0.pc` (glib version spec and the order of `Requires.private`). Under the built loader, `gst-inspect-1.0` lists 76 plugins and 1001 features with none blacklisted, and `vp8enc`/`avenc_mpeg4` pipelines run (the plugin scanner has to run through the built loader too).
- `//:timezone`: `build/tools/tzdata.sh` runs `zic` over the tzdata sources into `stage/tzdata` and writes `etc/timezone` and `etc/localtime` from the `openwave_timezone` argument (default `Europe/Istanbul`). The result is identical to `rootfs/usr/share/zoneinfo`.
- `//:keyboard`: `qt_virtualkeyboard`, a stage package built with the Qt target toolchain file that the Qt recipe writes.
- `//:waydroid_bindings`: `python-headers` (CPython 3.14.9, only `inclinstall`, plus the `python-3.14.pc` file; `CC` is set without `-rtlib=compiler-rt`, because that flag makes clang warn on compile-only checks and configure's `-Werror` SIMD test then fails. `pyconfig.h` differs from the SDK only in `HAVE_UUID_H`/`HAVE_UUID_GENERATE_TIME_SAFE`, since libuuid is in the sysroot now) and `pygobject` (meson, no pycairo).
- `//:wpe_adapter` (`wpe-qt-adapter`) is in no aggregate group. WPE cannot be built, so the adapter's WPE headers and libraries exist only in the SDK sysroot: installed mode verifies the adapter's outputs there, build mode cannot build it.
- Not converted: modem (ModemManager, libqmi, libmbim).
- The driver now removes a package's previous install from the install root before it reconfigures. Without that, a reconfigure found the package's own earlier libsoup and libavcodec in the sysroot and skipped building them as subprojects.

### Waydroid host dependencies (`//:waydroid_host`)

- `//:waydroid_host` = `waydroid_bindings` plus two stage packages: `iproute2` 7.3.0 (`sbin/ip` and `usr/share/iproute2/*`) and `iptables` 1.8.13 (autotools, legacy nftables-less build, `usr/sbin/xtables-legacy-multi` and the `xtables` modules). In installed mode they are empty groups.
- Both archives are fetched with `fetch_source` (pinned URL and sha256 as in the legacy script) from `third_party/archives`, which now holds the two verified tarballs that the legacy build had left under `out/sdk-dependencies`, so nothing is downloaded when they are present.
- iproute2 has no autotools configure. Its `config.mk` is written by GN at `gn gen` time and seeded into the source copy, and the build runs `make SUBDIRS="lib ip"` with the legacy `CFLAGS`/`LIBNETLINK`/`LDLIBS`; only `ip` and the `etc/iproute2` data files are copied (`skip_install`, `install_files`).
- Stage packages now use a private root (`private_root`, driver option `--private-root`): their files are not checked against other packages' manifests. Before this, iproute2's `sbin/ip` collided with the raw BusyBox install, which also has `ip`.
- Checks: `ip -V` and `ip link show` run under the built loader, `iptables --version` reports 1.8.13 (legacy). The iptables file list equals the legacy staging tree and `rt_tables`, `iptables.xslt` and `xtables.pc` are byte-identical. Which `ip` goes into the image (BusyBox applet or iproute2) is a Stage 7 decision.

## Userspace (`//:userspace`, Stage 6)

- `//:userspace` = `selinux`, `sdk`, `apps`, `daemons`, `userspace_config` and `userspace_libs` (mpg123). Everything except `selinux` is an empty group in installed mode, because these are stage packages (the SDK sysroot does not contain them); build mode (`openwave_sysroot_mode="build"`) builds them under `stage/<name>`.
- `//:selinux` (`//build/third_party/selinux-policy`) runs `scripts/openwave-tool policy-stage`: it compiles the policy on the host, runs the QA policy inspector and the file-context test, and stages `etc/selinux` into `stage/selinux-policy`. Inputs come from its own `build-manifest.json`, which becomes the depfile. It works in both modes (it only needs libselinux/libsepol in the active sysroot, linked into a shim SDK directory). The policy, `kernel.cil`, `services.cil`, file contexts and config are byte-identical to what the legacy script produces from the same sources.
- `//:sdk` (`//build/userspace/sdk`, stage package `openwave_sdk`) builds `userspace/sdk` with CMake into `stage/openwave-sdk` with prefix `/`, so it has the SDK layout (`include/OpenWave`, `lib/cmake/OpenWaveSDK`, `sysroot/<triple>/usr/lib64/libopenwave-*`). The libraries include each other with `<OpenWave/X.h>`, which only worked against headers installed by an earlier SDK build; the `openwave_sdk_headers` action (`scripts/openwave-tool sdk-headers`) links every library header into `external/openwave_sdk_headers/OpenWave` and that directory is passed as `-I`. The driver option `symlinks` links `usr/include/glib-2.0` and `usr/lib64/glib-2.0` of the SDK to the real sysroot, because the exported include paths are relative to the SDK. Compared with the legacy SDK install, all non-binary files are identical.
- `//:apps` (`ocean_app` template in `build/templates/ocean.gni`): OceanLauncher (`com.openwave.shell`), Settings, Files, Photos, Unarchiver, Calculator and Notes, each built from its own `CMakeLists.txt` as a separate package, with `OpenWaveSDK_DIR` pointing at the SDK stage. The apps declare only `CXX` or only `C` where the combined `userspace` project enabled both, so `-DCMAKE_PROJECT_INCLUDE=build/cmake/enable-languages.cmake` enables both after `project()`. Compared with the legacy staging tree, all files except the executables are identical, every executable resolves all libraries under the built loader, and `ocean-calculator` starts (offscreen) and keeps running.
- OceanBrowser is not built in build mode: it needs WPE headers and libraries, which exist only in the SDK sysroot (WPE is unbuildable).
- `userspace/qa/*Harness.h` included the app headers as `../../../OceanLauncher/...`, which only resolved because the legacy build directory sits three levels below the repository. They now use `../../OceanLauncher/...`, which is correct relative to the including file (this change is in the repository's own files, not in the GN tree).
- `//:daemons` builds the legacy `userspace/daemons/Makefile` in place (`DAEMONS_BUILD` in the work directory, `CC`/`CXX` extended with the SDK stage's include and library directories). `connectivityd` is built against the prebuilt `libnm` and its headers, which the SDK stage links in from the SDK sysroot (NetworkManager itself still has no build recipe and comes from the base rootfs). appd, permissiond, promptd and identityd are built by the RPM specs and belong to Stage 7. Compared with the legacy staging tree, all non-binary files are identical.
- `//:userspace_config` (`scripts/openwave-tool install-files`) stages the files that `userspace/CMakeLists.txt` installs (D-Bus interfaces and 12 configuration files). All 26 files are identical to the legacy staging tree. The static `openwave-logger` and `openwave-selinux` libraries of that project are not installed and have no consumers, so they are not built.
- `mpg123` (`//:userspace_libs`) is a sysroot package, as in the legacy `userspace.sh`; libzip stays a source dependency of OceanUnarchiver (`add_subdirectory`).
- New driver option `--symlink`; `openwave-tool` commands `policy-stage`, `sdk-headers` and `install-files`.

## RPM packages and the root filesystem (Stage 7)

- `rpm_package` (`build/templates/rpm.gni`) runs `scripts/openwave-tool build-rpm`, which stages a tree and/or a stage package, applies the `finish` rules from `packaging/packages.json` (bundled libraries, `base_provided` checks, pruning) and runs the sysroot's own `rpmbuild` through the built loader. Output is `rpms/<name>-<version>-<release>.<arch>.rpm`. `openwave_rpm_release` (default `1`) sets the release.
- `//build/packaging` defines `openwave_platform`, `openwave_filesystem`, `openwave_runtime`, `openwave_permissiond`, `openwave_promptd`, `openwave_appd`, `openwave_appdeploy` and `openwave_keyboard`; `//:rpms` builds them. In installed mode only the two tree-based RPMs (platform, filesystem) build; the others are empty groups, like the stage packages they depend on.
- Metadata, file lists, modes, owners, provides, requires and scripts of all eight match the legacy RPMs. Only the ELF payloads differ.
- `//:rootfs` (`//build/rootfs`, build mode only) merges the stage trees of busybox, util-linux, iproute2, iptables, tzdata, selinux-policy, userspace-config, daemons, the six apps and the SDK runtime (`sysroot/<triple>` of the SDK stage, without headers) with `scripts/openwave-tool merge-trees`, then runs `scripts/openwave-tool assemble-rootfs` on it. Files that are identical in two stages are accepted; differing ones fail the merge.
- `OPENWAVE_ROOTFS_REPORT` and `OPENWAVE_MESA_RECORD` tell the assembler where its report goes and where the Mesa build record is. The Mesa build record that it verifies is written by `//build/third_party/mesa:mesa_record` from the Meson options and the installed libraries.
- `--base` is the existing `//rootfs`: it still supplies content that has no GN recipe (Python, NetworkManager, iwd, the WPE engine, lxc/waydroid, firmware). systemd and its D-Bus build are not merged here, because the legacy flow installs them in the image step (`openwave-tool stage-systemd`), which is Stage 8.
- After assembly the tree is hardened: group and other write bits are removed everywhere except sticky directories (appd hides bundles under group-writable directories).
- Directory modes recorded in a package manifest are now applied when the driver creates directories and reconciled on every run (shared directories whose mode differs between packages are left alone). Without this, `install -d -m 0700` directories such as `var/lib/bluetooth` and `var/log/openwave` lost their mode. The driver also runs with `umask 022`.
- Depfiles skip file names containing `^` (ninja splits on it) and, for the rootfs, symlinks (`rootfs/etc/mtab` points at `/proc/self/mounts`, which always looks newer).
- Changing anything that is part of a package manifest (such as directory modes) makes every package reinstall, and the new file times recompile everything downstream. Check `ninja -n` first.
- Comparison with the current `rootfs/` (6199 entries vs 6205): 697 ELF files differ (rebuilt), `mesa-build.json` and the glib `__pycache__` files differ (hashes, bytecode), 397 modes differ only by the removed write bits, and `libpng16.so.16` points at 16.58.0 instead of 16.53.0. New: 13 entries from openssl (`etc/ssl/openssl.cnf`, `misc`, `ct_log_list.cnf`), avahi (`etc/avahi/services/*ssh*`) and `libjpeg.so.8`. Missing from the GN output: `libffi.so.7` (the GN libffi is a newer soname), the old `libpng16.so.16.53.0` and the WPE engine directory (unbuildable). `libjpeg.so.8.3.2` is 0644 instead of 0755.
- Not validated: the GN rootfs has not been booted or turned into an image.

## Image (Stage 8, `//:disks`)

- `//:disks` (`//build/image`, build mode only) produces `system.img` and `userdata.img` in `$root_build_dir/disk` (never in `out/disk`). Arguments: `openwave_image_size` (3G), `openwave_data_size` (16G, sparse), `openwave_image_min_free_gb` (12).
- `image_tree` (`build/tools/image-tree.sh`) copies the GN rootfs and runs the boot preparation on the copy: `openwave-tool prepare-boot` (early-boot check binary, SELinux policy compile with the QA policy checks, systemd overlay, RPM installation, account layout), `openwave-tool validate-rootfs` and `openwave-tool selinux --verify-only`. The systemd stage, the D-Bus stage, the runtime stage (the merged `rootfs-stage`), the RPM directory and the boot build directory are passed through environment variables (`OPENWAVE_SYSTEMD_STAGE`, `OPENWAVE_DBUS_STAGE`, `OPENWAVE_SYSTEMD_SYSROOT`, `OPENWAVE_RPM_DIR`, `OPENWAVE_BOOT_BUILD`). Its depfile lists every input tree, so a change in any of them reruns it.
- `disks` (`build/tools/image-disks.sh`) runs the legacy `make_split_images` from `scripts/steps/image-functions.sh` unchanged (split-rootfs, fakeroot mke2fs, debugfs, e2fsck, SELinux labelling of both images), verifies the policy again and publishes with the legacy rules of `disks.sh`: an existing `userdata.img` is kept, an existing `system.img` becomes `system.img.previous`, `MOUNTING.md` is copied, and a lock prevents two builds.
- RPM installation uses the host rpm from `out/appdeploy-test/host-rpm` (`OPENWAVE_HOST_RPM`), as in the legacy flow; the GN-built rpm is not used for installation.
- Checks: the image tree compared with the one the earlier image script made from the current `rootfs/` and the legacy inputs: 6753 vs 6756 entries, only rebuilt ELF files (831), `mesa-build.json`, the RPM database (digests of the rebuilt files), the removed write bits, 13 new entries (openssl, avahi, libjpeg, libpng) and 10 missing ones (libffi.so.7, the old libpng, the WPE engine, and the `libopenwave-{identity,prompts,filechooser}.so` development symlinks that the legacy runtime step copied from the SDK sysroot). Both images pass `e2fsck -fn`. The SELinux label of every one of the 6744 paths that exist in both this system image and the production `out/disk/system.img` is identical.
- Boot test (QEMU, KVM, kernel `out/linux`, SELinux `enforcing=1`): the GN `system.img` boots to the Graphical Interface target in a GTK/virgl window and again with `scripts/openwave-tool test-boot --graphics` (`-snapshot`, so the images are not written). The guest log has no `FAILED` unit and no SELinux denial, the 64 started units are the same as with the production `out/disk/system.img` on the same userdata, and the screenshot shows the launcher with its five dock apps, identical to the production system image on the same fresh userdata. A clean `system_powerdown` unmounts `/Data` and powers off.
- Not validated: the apps were not opened or used, no Android/Waydroid session was started, nothing was tested with real network or audio, and `userdata.img` has not been compared with the production one. The kernel is still the prebuilt `out/linux` one; GN does not build it. `//:disks` is an empty group in installed mode.
