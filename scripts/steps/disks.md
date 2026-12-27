# OpenWave disks

Build both with one command, from the repository root, after configuring the build as described in the top-level `README.md`:

```sh
./build-openwave -C out/openwave disks
```

It writes the disks to `out/openwave/disk/`. The previous system disk is kept as `system.img.previous`. An existing `userdata.img` is never overwritten; move it away to get a fresh one.

| File | Filesystem label | Size | Contents | Mounted |
|---|---|---|---|---|
| `system.img` | `OpenWave` | 3 GiB | The OS | `/`, read-only |
| `userdata.img` | `OpenWaveData` | 16 GiB | Apps, settings, user files | `/Data`, read-write |

Both are plain ext4 images without a partition table, with SELinux labels already set.

## How OpenWave mounts them

1. The kernel mounts the system disk as `/`. It needs `root=` pointing at that disk.
2. systemd finds the userdata disk by its label, `OpenWaveData`, and mounts it at `/Data`.
3. It then bind-mounts `/Data/Applications` on `/Applications`, `/Data/SystemData/var` on `/var`, and `/Data/SystemData/opt` on `/opt`.

If the userdata disk is missing or damaged, the boot stops in emergency mode.

## Kernel command line

```
root=/dev/vda ro rootfstype=ext4 init=/sbin/init security=selinux selinux=1 enforcing=1
```

`/dev/vda` is the first virtual disk. On hardware, use `root=PARTUUID=<uuid of the system partition>`; `root=LABEL=` does not work without an initramfs.

## QEMU

From the repository root:

```sh
./run-openwave --kernel out/openwave/kernel/install/bzImage --image out/openwave/disk/system.img --data-image out/openwave/disk/userdata.img
```

With no `--image` the runner uses `out/disk/system.img` and `out/disk/userdata.img`. It mounts the system disk read-only with SELinux enforcing, and writes only to the userdata disk. Use `--data-image` with a copy of `userdata.img` if you want to keep the original clean.

It starts QEMU without a network card. The guest gets internet only through a host USB Wi-Fi adapter (Samsung 04e8:2018 is detected automatically); give QEMU access to it first with the `setfacl` command the runner prints. While QEMU holds the adapter, the host cannot use it. Without an adapter, add `--usb-wifi none`; the guest then has no network.

The shell uses the size passed with `--resolution` (default 544x960): the launcher reads it from the kernel command line and overrides the mode in `/etc/openwave/kms.json`. Leave `zoom-to-fit` off in a window: with it on, QEMU resizes the guest screen to the window.

## On a real disk

These steps have not been tried on hardware.

1. Create a system partition of at least 3 GiB and a userdata partition of at least 16 GiB.
2. Write the images. Replace `sdX1` and `sdX2`, and check them twice: this erases both partitions.

   ```sh
   sudo dd if=system.img of=/dev/sdX1 bs=4M conv=fsync status=progress
   sudo dd if=userdata.img of=/dev/sdX2 bs=4M conv=fsync status=progress
   ```

3. If the userdata partition is bigger than 16 GiB, grow the filesystem to fill it:

   ```sh
   sudo e2fsck -f /dev/sdX2 && sudo resize2fs /dev/sdX2
   ```

4. Get the system partition's UUID for the kernel command line:

   ```sh
   sudo blkid -s PARTUUID -o value /dev/sdX1
   ```

A bootloader and a kernel for the device are not part of these images.

## Looking inside an image on your PC

```sh
sudo mkdir -p /mnt/openwave/system /mnt/openwave/data
sudo mount -o loop,ro,noload system.img /mnt/openwave/system
sudo mount -o loop,ro,noload userdata.img /mnt/openwave/data
sudo umount /mnt/openwave/system /mnt/openwave/data
```

Keep them read-only: files written from your PC get no SELinux label, so OpenWave is likely to be denied access to them.

## Updating

Replace `system.img` only. Keep your `userdata.img`: it holds your apps and files.
