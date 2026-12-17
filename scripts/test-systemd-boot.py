#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import socket
import shlex
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def qmp(path, command, arguments=None):
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(10)
        client.connect(str(path))
        stream = client.makefile('rb')
        json.loads(stream.readline())
        for request in ('qmp_capabilities', command):
            payload = {'execute': request}
            if request == command and arguments is not None:
                payload['arguments'] = arguments
            client.sendall(json.dumps(payload).encode() + b'\n')
            while True:
                reply = json.loads(stream.readline())
                if 'error' in reply:
                    raise RuntimeError(reply)
                if 'return' in reply:
                    break


def screenshot(path, name, output):
    ppm = output / f'{name}.ppm'
    qmp(path, 'screendump', {'filename': str(ppm)})
    try:
        from PIL import Image
        Image.open(ppm).save(output / f'{name}.png')
        ppm.unlink()
    except Exception as error:
        (output / f'{name}.png.error').write_text(str(error) + '\n')


def main():
    parser = argparse.ArgumentParser(description='Boot a systemd OpenWave image in QEMU with an immutable base image')
    parser.add_argument('--image', type=Path, required=True)
    parser.add_argument('--data-image', type=Path, help='userdata image attached as the second disk (omit to test a missing disk)')
    parser.add_argument('--kernel', type=Path, default=ROOT / 'out/linux/arch/x86/boot/bzImage')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--selinux', choices=('enforcing', 'permissive', 'off', 'config'), default='enforcing')
    parser.add_argument('--seconds', type=int, default=90)
    parser.add_argument('--memory', type=int, default=2048)
    parser.add_argument('--run', help='command line executed by systemd.run in the guest, followed by poweroff')
    parser.add_argument('--target', help='systemd.unit= override')
    parser.add_argument('--extra', default='', help='extra kernel command line words')
    parser.add_argument('--audit-unlimited', action='store_true', help='lift the kernel audit printk rate limit before systemd starts, to see every denial')
    parser.add_argument('--graphics', action='store_true',
                        help='attach a virtio-vga display without opening a window; screenshots are taken over QMP')
    parser.add_argument('--window', action='store_true',
                        help='show the guest display in a GTK window on this desktop (implies --graphics)')
    parser.add_argument('--screenshot', type=int, action='append', default=[], metavar='SECONDS',
                        help='take a screenshot this many seconds after start (repeatable; needs --graphics)')
    parser.add_argument('--nic', default='none', help='QEMU -nic argument, for example user,model=virtio-net-pci')
    parser.add_argument('--smp', type=int, default=2)
    parser.add_argument('--keep-changes', action='store_true', help='write guest changes into the image instead of discarding them')
    args = parser.parse_args()
    args.graphics = args.graphics or args.window
    if args.screenshot and not args.graphics:
        parser.error('--screenshot needs --graphics')
    image = args.image.resolve()
    kernel = args.kernel.resolve()
    if not image.is_file() or not kernel.is_file():
        parser.error('image and kernel must exist')
    data_image = args.data_image.resolve() if args.data_image else None
    if data_image is not None and not data_image.is_file():
        parser.error('the userdata image must exist')
    if args.keep_changes and any(ROOT / 'out' not in path.parents for path in (image, data_image) if path):
        parser.error('--keep-changes only works on images under out/')
    args.output.mkdir(parents=True, exist_ok=False)
    append = ['root=/dev/vda', 'rw', 'rootfstype=ext4', 'init=/sbin/init', 'console=ttyS0,115200',
              'loglevel=7', 'ignore_loglevel', 'systemd.log_target=console', 'systemd.log_level=info',
              'systemd.journald.forward_to_console=1', 'audit=1', 'audit_backlog_limit=32768']
    if args.audit_unlimited:
        append = [word for word in append if not word.startswith('init=')]
        append.append('init=/bin/sh')
    if args.selinux == 'enforcing':
        append += ['security=selinux', 'selinux=1', 'enforcing=1']
    elif args.selinux == 'config':
        append += ['security=selinux', 'selinux=1']
    elif args.selinux == 'permissive':
        append += ['security=selinux', 'selinux=1', 'enforcing=0']
    else:
        append += ['selinux=0']
    if args.target:
        append.append('systemd.unit=' + args.target)
    if args.run:
        if '"' in args.run:
            parser.error('--run must not contain double quotes')
        append += ['systemd.run="' + args.run + '"', 'systemd.run_success_action=poweroff-force',
                   'systemd.run_failure_action=poweroff-force']
    if args.graphics:
        append += ['video=Virtual-1:544x960@60e', 'OPENWAVE_DISPLAY_MODE=544x960', 'OPENWAVE_QEMU_POINTER=1']
    if args.extra:
        append.append(args.extra)
    if args.audit_unlimited:
        append += ['--', '-c', '"mount -t proc proc /proc; echo 0 > /proc/sys/kernel/printk_ratelimit; exec /sbin/init"']
    accel = ['-accel', 'kvm', '-cpu', 'host'] if os.access('/dev/kvm', os.R_OK | os.W_OK) \
        else ['-accel', 'tcg,thread=multi', '-cpu', 'max']
    serial = args.output / 'serial.log'
    command = ['qemu-system-x86_64', '-name', 'OpenWave systemd test', '-machine', 'q35', *accel,
               '-smp', str(args.smp), '-m', str(args.memory), '-kernel', str(kernel), '-append', ' '.join(append),
               '-drive', f'if=none,id=root,file={image},format=raw',
               '-device', 'virtio-blk-pci,drive=root',
               *(['-drive', f'if=none,id=data,file={data_image},format=raw',
                  '-device', 'virtio-blk-pci,drive=data'] if data_image else []),
               *([] if args.keep_changes else ['-snapshot']),
               '-nic', args.nic, '-display', 'gtk,gl=on,zoom-to-fit=off' if args.window else 'none', '-monitor', 'none', '-serial', f'file:{serial}',
               '-no-reboot']
    sock = Path('/tmp') / f'openwave-systemd-boot-{os.getpid()}.qmp'
    if args.graphics:
        command += ['-device', ('virtio-vga-gl' if args.window else 'virtio-vga') + ',xres=544,yres=960', '-device', 'virtio-keyboard-pci',
                    '-device', 'qemu-xhci,id=usb', '-device', 'usb-tablet,bus=usb.0',
                    '-qmp', f'unix:{sock},server=on,wait=off']
    (args.output / 'command.txt').write_text(' '.join(shlex.quote(part) for part in command) + '\n')
    (args.output / 'hashes.txt').write_text(f'image {digest(image)}\nkernel {digest(kernel)}\n' + (f'data {digest(data_image)}\n' if data_image else ''))
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    deadline = time.monotonic() + args.seconds
    timed_out = False
    started = time.monotonic()
    shots = sorted(args.screenshot)
    while process.poll() is None:
        if shots and time.monotonic() - started >= shots[0]:
            when = shots.pop(0)
            try:
                screenshot(sock, f'screenshot-{when:04d}s', args.output)
            except (OSError, RuntimeError, ValueError) as error:
                (args.output / f'screenshot-{when:04d}s.error').write_text(str(error) + '\n')
        if time.monotonic() >= deadline:
            timed_out = True
            process.terminate()
            try:
                process.wait(10)
            except subprocess.TimeoutExpired:
                process.kill()
            break
        time.sleep(0.5)
    sock.unlink(missing_ok=True)
    error = process.stderr.read().decode(errors='replace') if process.stderr else ''
    (args.output / 'qemu-stderr.txt').write_text(error)
    print(f'qemu exited with {process.returncode}{" (timed out)" if timed_out else ""}; log: {serial}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
