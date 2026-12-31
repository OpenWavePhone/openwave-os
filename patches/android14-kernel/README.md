# Android 14 kernel for OpenWave on Cuttlefish

Patches for Google's `android14-6.1` kernel, so that OpenWave can run on top of Android in Cuttlefish with sandboxed apps
and systemd. They are for a test device. OpenWave's own images use the kernel in `linux/`, not this one.

Base: `https://android.googlesource.com/kernel/common`, branch `android14-6.1`, commit
`d183e54960abf0206eb2df410c2a9ab2c36b6030` (6.1.195).

- `0001-lsm-add-the-hooks-landlock-abi-6-needs.patch` adds the two security hooks that 6.1 lacks, `file_truncate` and
  `inode_free_security_rcu`. AppArmor and TOMOYO get `file_truncate` too, because `ftruncate()` now calls it instead of
  `path_truncate`.
- `0002-landlock-update-to-abi-6-from-linux-6.12.patch` replaces Landlock (ABI 2) with the one from `linux-6.12.y`,
  commit `013075f5de70b3c9e3d12bd3fd15e18faad91552` (6.12.123, ABI 6). `appd` refuses to start a sandboxed app with less.
- `0003-x86-gki-turn-on-what-openwave-needs.patch` turns on Landlock, PID and user namespaces, System V IPC, the `pids`
  cgroup, `FHANDLE`, `DEVTMPFS` and `AUTOFS_FS` in the x86_64 `gki_defconfig`.
- `0004-selinux-give-memory-files-their-own-class.patch` brings the SELinux class `memfd_file` and the policy capability
  `memfd_class` from Linux 7.2. OpenWave's rules need them: without the class, a memory file gets the label of files in
  `/run`, and systemd can start no service.

## Differences from Landlock in 6.12

Only what 6.1 requires: older names for the LSM registration, `struct fd` and the file owner. One of them changes
behaviour. An app without the device-ioctl right may not call `FS_IOC_GETFSUUID` or `FS_IOC_GETFSSYSFSPATH` on a device.
In 6.12 the kernel answers these itself. 6.1 does not know them and would hand them to the device's driver.

## Build

On an x86_64 machine, in an empty folder, with `OPENWAVE` set to this repository:

```sh
repo init -u https://android.googlesource.com/kernel/manifest -b common-android14-6.1 --depth=1
repo sync -c -j8
cd common
git fetch --depth 1 https://android.googlesource.com/kernel/common d183e54960abf0206eb2df410c2a9ab2c36b6030
git checkout FETCH_HEAD
git apply --index "$OPENWAVE"/patches/android14-kernel/*.patch
cd ..
tools/bazel run //common-modules/virtual-device:virtual_device_x86_64_dist -- --dist_dir="$PWD/dist"
```

This gives `dist/bzImage` and `dist/initramfs.img`. Always use the two together: the new options change kernel structures,
so modules from another build do not fit.

## Start

With the Cuttlefish tools and Android images you already have, from the folder you normally launch from:

```sh
stop_cvd
launch_cvd -daemon -kernel_path="$DIST/bzImage" -initramfs_path="$DIST/initramfs.img"
```

`DIST` is the full path of the `dist` folder above. Cuttlefish may rebuild its disks when the kernel changes, which resets
Android's data partition. Copy anything you need from it first. Leave out the two options to go back to the old kernel.

Then check, with `adb root` done:

```sh
adb shell uname -r                          # 6.1.195-android14-11-...
adb shell cat /sys/kernel/security/lsm      # contains landlock
adb shell ls /proc/self/ns                  # contains pid and user
```

## What has been checked

- The patches apply in order to the base commit, and the whole x86_64 kernel and its modules build without errors or
  warnings. That build used Clang 21 on an ARM64 machine, gzip instead of LZ4 compression and no debug information.
- That kernel boots in QEMU without warnings. It reports Landlock ABI 6 and enforces the same rules that `appd` sets.
  Namespaces, file handles, System V shared memory and devtmpfs work. autofs and the `pids` cgroup are present, but were
  not tried.
- Linux 6.12.123's own Landlock tests ran on it, 387 in all: 362 pass, 5 are skipped because they need `hostfs`, and 20
  network tests fail because they need MPTCP, which Android's kernel leaves off. `fs_test.c` needed two changes first: a
  helper that 6.12.123 calls but does not define, and the two `ioctl` checks that differ on purpose (see above).
- An ARM64 build of the same sources runs OpenWave itself, with its own SELinux rules enforcing, in QEMU with KVM. The
  Android 14 container, an incoming call, an incoming text and a sandboxed app work. This was tried both without
  `devtmpfs`, with Mooring (`userspace/mooring`) filling `/dev`, and with it. Leave out `cgroup_disable=pressure` from
  Google's built-in command line, because `systemd-oomd` needs it.
- Not checked: Google's own build (the commands above), Cuttlefish's extra modules, and running under Android.

## Known limits

- Android's compatibility list for this release asks for `FHANDLE` and `SYSVIPC` to be off, so the kernel no longer passes
  Android's own kernel check. systemd needs `FHANDLE`.
- User namespaces give unprivileged programs more of the kernel to reach. Android's prebuilt kernel has them off.
- Under Android in Cuttlefish, Android's SELinux policy stays active, and OpenWave's does not load.
- The kernel's own Landlock tests in `tools/testing/selftests/landlock` are still the 6.1 versions, for ABI 2.
