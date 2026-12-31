# Mooring

Mooring ties the kernel's devices to `/dev`. It is for Android's kernels, which are built without `devtmpfs`, so that
nothing fills `/dev` there.

The kernel still lists every device in `/sys/dev/char` and `/sys/dev/block` with its name and number. Mooring makes the
matching device files. They are real device files and not links, because a link to `/sys` would not open the driver.

## How it runs

1. The kernel starts it as the first program: `init=/usr/lib/openwave/mooring`. It mounts `/dev`, fills it and becomes
   systemd.
2. `openwave-mooring.service` (`mooring watch`) then listens to the kernel for as long as the system runs, and adds and
   removes devices. udev only sets owners, modes and links; it does not make device files any more.

`mooring list` shows what it would make, and changes nothing. On a kernel with `devtmpfs`, Mooring leaves `/dev` alone.

## Good to know

- `/dev` is a `ramfs`. SELinux labels a file system by its kind, and `tmpfs` already stands for `/run` and others. With
  `ramfs`, `/dev` gets the same label as a `devtmpfs`.
- systemd starts before udev. It listens to udev only if `/dev` is a `devtmpfs` or `/run/udev/control` is there, and
  without that it waits for the data disk in vain. So Mooring leaves an empty socket at that place, and systemd replaces
  it with udev's own.
- `policy/` also has three rights that only Android's 6.1 kernel needs: for the mark above, for image files behind loop
  devices, and for mounting `binderfs`.
- A new device is announced a second time once its file is there. Otherwise udev could look for it too early.
- A device needs a driver in the kernel. Mooring can't add one.
- `devtmpfs` is not all that Android's kernels leave out. OpenWave also needs `FHANDLE`, `PID_NS`, `USER_NS` and Landlock
  (ABI 6), which only the kernel can provide. See `patches/android14-kernel`.

## Building and testing

```sh
clang -std=gnu11 -O2 -DMOORING_SELINUX mooring.c -o mooring -lselinux
python3 tests/test_mooring.py
```

The tests need `fakeroot`, but not root. One of them compares Mooring's list with the real `/dev` of the computer.

`policy/` is an extension of OpenWave's SELinux policy: add the folder to `OPENWAVE_POLICY_EXTENSIONS`.
