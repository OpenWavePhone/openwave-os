#!/usr/bin/env python3
"""Bounded raw-QEMU GTK/VirGL boot with immutable base image and serial evidence.

This collects evidence, not an automatic claim that every service is healthy.
No VNC or persistent guest writes are used. Host USB Wi-Fi passthrough is
available only through the explicit --usb-wifi hardware test option.
"""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import socket
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def qmp_command(path, command, arguments=None):
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(5)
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


def drive_keyboard(process, qmp, output, deadline):
    """Inject hardware events only after each guest field is ready."""
    injected = []
    sequence = (('a',), ('b',), ('shift', 'c'), ('backspace',), ('shift', 'd'))
    try:
        for target in ('shell', 'client'):
            marker = 'KEYBOARD_QA_READY ' + target
            while True:
                serial_path = output / 'serial.log'
                serial = serial_path.read_text(errors='replace') if serial_path.exists() else ''
                if 'KEYBOARD_QA_FAIL' in serial:
                    raise RuntimeError('Guest keyboard check failed')
                if marker in serial:
                    break
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError('Timed out waiting for ' + marker)
                time.sleep(0.1)
            for chord in sequence:
                qmp_command(qmp, 'send-key', {'keys': [
                    {'type': 'qcode', 'data': code} for code in chord], 'hold-time': 50})
                injected.append({'target': target, 'qcodes': chord})
                time.sleep(0.15)
    finally:
        (output / 'keyboard-input.json').write_text(json.dumps(injected, indent=2) + '\n')


_INPUT_REQUEST = re.compile(r'WAYDROID_QA INPUT tap (\d{1,4}) (\d{1,4}) seq=(\d{1,4})')
_KEY_REQUEST = re.compile(r'WAYDROID_QA INPUT key (home|esc) seq=(\d{1,4})')
_SWIPE_REQUEST = re.compile(r'WAYDROID_QA INPUT swipe (\d{1,4}) (\d{1,4}) (\d{1,4}) (\d{1,4}) seq=(\d{1,4})')


def serve_waydroid_input(qmp, serial, done, log):
    """Answer each new guest tap request once with real tablet input.

    Coordinates are screen pixels of the 544x960 virtio-vga output; QEMU's
    absolute pointer range is 0..32767. Down and up are separate events.
    """
    for qcode, seq in _KEY_REQUEST.findall(serial):
        if seq in done:
            continue
        done.add(seq)
        try:
            qmp_command(qmp, 'send-key', {'keys': [{'type': 'qcode', 'data': qcode}], 'hold-time': 80})
            log.append({'seq': int(seq), 'key': qcode, 'sent': True})
        except (OSError, ValueError, RuntimeError) as error:
            log.append({'seq': int(seq), 'key': qcode, 'sent': False, 'error': str(error)})
    for x1, y1, x2, y2, seq in _SWIPE_REQUEST.findall(serial):
        if seq in done:
            continue
        done.add(seq)
        record = {'seq': int(seq), 'swipe': [int(x1), int(y1), int(x2), int(y2)]}
        try:
            steps = 12
            for step in range(steps + 1):
                x = int(x1) + (int(x2) - int(x1)) * step / steps
                y = int(y1) + (int(y2) - int(y1)) * step / steps
                qmp_command(qmp, 'input-send-event', {'events': [
                    {'type': 'abs', 'data': {'axis': 'x', 'value': min(32767, int(x * 32767 / 543))}},
                    {'type': 'abs', 'data': {'axis': 'y', 'value': min(32767, int(y * 32767 / 959))}}]})
                if step == 0:
                    qmp_command(qmp, 'input-send-event', {'events': [
                        {'type': 'btn', 'data': {'down': True, 'button': 'left'}}]})
                    time.sleep(1.0)
                time.sleep(0.05)
            qmp_command(qmp, 'input-send-event', {'events': [
                {'type': 'btn', 'data': {'down': False, 'button': 'left'}}]})
            log.append(dict(record, sent=True))
        except (OSError, ValueError, RuntimeError) as error:
            log.append(dict(record, sent=False, error=str(error)))
    for x, y, seq in _INPUT_REQUEST.findall(serial):
        if seq in done:
            continue
        done.add(seq)
        ax = min(32767, int(int(x) * 32767 / 543)); ay = min(32767, int(int(y) * 32767 / 959))
        position = [{'type': 'abs', 'data': {'axis': 'x', 'value': ax}},
                    {'type': 'abs', 'data': {'axis': 'y', 'value': ay}}]
        try:
            qmp_command(qmp, 'input-send-event', {'events': position})
            qmp_command(qmp, 'input-send-event', {'events': [
                {'type': 'btn', 'data': {'down': True, 'button': 'left'}}]})
            time.sleep(0.08)
            qmp_command(qmp, 'input-send-event', {'events': [
                {'type': 'btn', 'data': {'down': False, 'button': 'left'}}]})
            log.append({'seq': int(seq), 'x': int(x), 'y': int(y), 'sent': True})
        except (OSError, ValueError, RuntimeError) as error:
            log.append({'seq': int(seq), 'x': int(x), 'y': int(y), 'sent': False, 'error': str(error)})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', type=Path, required=True)
    parser.add_argument('--kernel', type=Path, default=ROOT / 'out/linux/arch/x86/boot/bzImage')
    parser.add_argument('--output', type=Path, required=True, help='New evidence directory')
    parser.add_argument('--mode', choices=('enforcing', 'permissive'), default='enforcing')
    parser.add_argument('--seconds', type=int, default=65)
    parser.add_argument('--drawer', action='store_true', help='Open Ocean using its existing --drawer option')
    parser.add_argument('--app-launch', action='store_true',
                        help='Request an ordinary confined Gallery launch through Ocean')
    parser.add_argument('--portal', action='store_true', help='Exercise Settings Wallpaper through the real portal services')
    parser.add_argument('--wifi-module', action='store_true', help='Open the registry Wi-Fi module in Settings, then unload and reload it')
    parser.add_argument('--quickmenu', action='store_true', help='Open the Quick Menu in Ocean, check its applets, switch appearance and capture screenshots')
    parser.add_argument('--keyboard', action='store_true', help='Inject QEMU hardware keys into Ocean and the confined Settings search field')
    parser.add_argument('--browser-ui', action='store_true', help='Walk through the Browser redesign (bar, menu, tabs, private, history, downloads, bookmarks, find, mobile page) and capture screenshots')
    parser.add_argument('--files', action='store_true', help='Open Files on Locations, move items to Trash, restore and empty it, with screenshots')
    parser.add_argument('--audio-backend', choices=('none', 'auto', 'pipewire', 'pa'), default='none', help='Host sound backend for the virtual sound card; none discards audio')
    parser.add_argument('--keep-changes', action='store_true', help='Write guest changes into a scratch QA image under out/ instead of discarding them')
    parser.add_argument('--gallery', action='store_true', help='Browse, favourite, trash and restore test photos in the installed Gallery')
    parser.add_argument('--files-transfer', action='store_true', help='Copy and move between Downloads and Android User Data in the installed Files')
    parser.add_argument('--unarchiver', action='store_true', help='Extract staged zip archives with the windowless Unarchiver through prompts, the chooser and Files-style launches')
    parser.add_argument('--gapless', action='store_true', help='Install the staged Gapless RPM, launch it, add test tracks to its library and capture screenshots')
    parser.add_argument('--logger', action='store_true', help='Check Logger launch correlation, identity, outage and restart behaviour')
    parser.add_argument('--bluetooth', metavar='VID:PID', help='Pass a host USB Bluetooth adapter through and check bluetoothd, the adapter, power and discovery')
    parser.add_argument('--late-network', type=int, metavar='SECONDS', help='Boot without a network card and hot-plug one after SECONDS, like Wi-Fi connecting after boot')
    parser.add_argument('--android-start', action='store_true', help='Start the installed Android Support, wait for the framework and Android apps, then stop it')
    parser.add_argument('--bluetooth-audio', action='store_true', help='With --bluetooth: connect the paired speaker, play a tone and check where the audio goes')
    parser.add_argument('--diagnostics', action='store_true', help='Check the read-only diagnostic bridge over a host-only telnet virtio port')
    parser.add_argument('--diagnostics-off', action='store_true', help='Check that the diagnostic bridge stays off without openwave.diagnostics=1')
    parser.add_argument('--android-package', action='store_true', help='Install, start, stop and remove the staged org.openwave.androidsupport package')
    parser.add_argument('--android-switch', action='store_true', help='With --android-package: let one Android application open another from inside Android and check that Ocean\'s Android window follows')
    parser.add_argument('--browser-download', action='store_true', help='Click download links in the Browser and capture the download pill and popup')
    parser.add_argument('--browser-actions', action='store_true', help='Exercise Browser downloads and web-app installation using a local HTTP fixture')
    parser.add_argument('--baseline', action='store_true', help='Record OW-106 boot milestones, idle memory and native launch timings')
    parser.add_argument('--baseline-warm', type=int, default=10, help='Warm launches per application with --baseline')
    parser.add_argument('--waydroid', action='store_true', help='Collect bounded Waydroid/framework diagnostics under enforcing SELinux')
    parser.add_argument('--android-kmsg', action='store_true',
                        help='With --waydroid under enforcing: bind /dev/kmsg into the container. '
                             'Needs a one-off diagnostic policy; the run is never a release result')
    parser.add_argument('--wayland-debug', action='store_true',
                        help='With --waydroid: log every Wayland request Ocean receives '
                             '(WAYLAND_DEBUG=server). Diagnostic only; output is very large')
    parser.add_argument('--mount-preflight', action='store_true',
                        help='Read-only Waydroid mount-helper prerequisites; no Android startup or mounts')
    parser.add_argument('--selinux-debug', action='store_true',
                        help='Allow permissive SELinux ONLY with --mount-preflight or --waydroid; '
                             'capture AVC evidence in disposable QEMU. Never a release result')
    parser.add_argument('--dns', action='store_true', help='With --app-launch, verify confined app access to live DNS and profile isolation')
    parser.add_argument('--power', choices=('poweroff', 'reboot'), help='Exercise confirmed Ocean power actions; reboot must boot again before powering off')
    parser.add_argument('--usb-wifi', help='Exercise a real host USB Wi-Fi adapter (VID:PID); temporarily detaches it from the host')
    parser.add_argument('--wifi-associate', action='store_true', help='With USB Wi-Fi, retry an existing saved guest profile and require DHCP/DNS')
    args = parser.parse_args()
    if args.dns and not args.app_launch:
        parser.error('--dns requires --app-launch')
    if args.wifi_associate and not args.usb_wifi:
        parser.error('--wifi-associate requires --usb-wifi')
    if sum(bool(value) for value in (args.portal, args.app_launch, args.power, args.usb_wifi and not args.wifi_module, args.keyboard, args.wifi_module, args.quickmenu, args.browser_actions, args.browser_ui, args.browser_download, args.android_package, args.files, args.files_transfer, args.gallery, args.gapless, args.unarchiver, args.logger, args.diagnostics, args.diagnostics_off, args.bluetooth, args.android_start, args.waydroid, args.mount_preflight)) > 1:
        parser.error('Run the portal, application, power, Wi-Fi and keyboard suites separately')
    longest = 1800 if args.waydroid or args.android_package or args.android_start or args.files_transfer or args.gallery else 600
    if not 10 <= args.seconds <= longest:
        parser.error(f'--seconds must be 10..{longest}')
    debug_allowed = (args.selinux_debug and (args.mount_preflight or args.waydroid)
                     and args.mode == 'permissive')
    if args.selinux_debug and not debug_allowed:
        parser.error('--selinux-debug requires --mount-preflight or --waydroid, and --mode permissive')
    if args.mount_preflight and args.mode == 'permissive' and not args.selinux_debug:
        parser.error('Permissive mount preflight requires explicit --selinux-debug')
    if (args.app_launch or args.portal or args.power or args.usb_wifi or
        args.keyboard or args.wifi_module or args.quickmenu or args.browser_actions or args.browser_ui or args.browser_download or args.android_package or args.files or args.files_transfer or args.gallery or args.gapless or args.unarchiver or args.logger or args.diagnostics or args.diagnostics_off or args.bluetooth or args.android_start or args.waydroid or
        args.mount_preflight) and args.mode != 'enforcing' and not debug_allowed:
        parser.error('Guest integration suites require enforcing mode')
    if args.keep_changes:
        scratch = args.image.resolve()
        if not scratch.is_relative_to(ROOT / 'out') or 'before-' in scratch.name or scratch.name == 'OpenWave.img':
            parser.error('--keep-changes only writes scratch images under out/, never OpenWave.img or its backups')
    usb = None
    audio_backend = args.audio_backend
    if audio_backend == 'auto':
        runtime = os.environ.get('XDG_RUNTIME_DIR', '')
        audio_backend = ('pipewire' if runtime and Path(runtime, 'pipewire-0').is_socket()
                         else 'pa' if runtime and Path(runtime, 'pulse/native').is_socket() else 'none')
    bluetooth_usb = None
    if args.bluetooth:
        if not re.fullmatch(r'[0-9a-fA-F]{4}:[0-9a-fA-F]{4}', args.bluetooth):
            parser.error('--bluetooth requires VID:PID')
        vendor, product = args.bluetooth.lower().split(':')
        bluetooth_usb = f'usb-host,bus=openwave-usb.0,vendorid=0x{vendor},productid=0x{product}'
    if args.usb_wifi:
        if not re.fullmatch(r'[0-9a-fA-F]{4}:[0-9a-fA-F]{4}', args.usb_wifi):
            parser.error('--usb-wifi requires VID:PID')
        vendor, product = args.usb_wifi.lower().split(':')
        for candidate in Path('/sys/bus/usb/devices').glob('*'):
            if (candidate / 'idVendor').is_file() and (candidate / 'idProduct').is_file() \
                and (candidate / 'idVendor').read_text().strip() == vendor \
                and (candidate / 'idProduct').read_text().strip() == product:
                node = Path('/dev/bus/usb') / f'{int((candidate / "busnum").read_text()):03d}' / f'{int((candidate / "devnum").read_text()):03d}'
                if not os.access(node, os.R_OK | os.W_OK):
                    parser.error(f'USB passthrough requires read/write access to {node}')
                usb = f'usb-host,bus=openwave-usb.0,vendorid=0x{vendor},productid=0x{product}'
                break
        if not usb:
            parser.error('The requested USB adapter is not attached')
    image, kernel = args.image.resolve(strict=True), args.kernel.resolve(strict=True)
    output = args.output.absolute()
    output.mkdir(parents=True, exist_ok=False)
    with (output / 'fsck.log').open('w') as log:
        subprocess.run(['e2fsck', '-fn', str(image)], stdout=log,
                       stderr=subprocess.STDOUT, check=True)
    hashes = {'image': digest(image), 'kernel': digest(kernel)}
    fixture = None
    if args.browser_actions or args.browser_ui or args.browser_download:
        from openwave_browser_fixture import BrowserFixture
        fixture = BrowserFixture()
    acceleration = ['-accel', 'kvm', '-cpu', 'host'] if os.access('/dev/kvm', os.R_OK | os.W_OK) \
        else ['-accel', 'tcg,thread=multi', '-cpu', 'max']
    qmp = Path('/tmp') / f'openwave-boot-{os.getpid()}.qmp'
    if qmp.exists():
        raise RuntimeError(f'QMP path already exists: {qmp}')
    append = ('root=/dev/vda rw rootfstype=ext4 init=/sbin/init console=tty0 '
              'console=ttyS0,115200 loglevel=7 ignore_loglevel audit_backlog_limit=32768 '
              'openwave.audit=verbose openwave.qa=boot OPENWAVE_QEMU_POINTER=1 '
              'video=Virtual-1:544x960@60e OPENWAVE_DISPLAY_MODE=544x960')
    if args.mode == 'permissive':
        append += ' openwave.selinux=permissive'
    if args.selinux_debug:
        append += (' log_buf_len=16M printk.time=1 openwave.qa=selinux-debug' if args.waydroid
                   else ' audit=1 log_buf_len=16M printk.time=1 openwave.qa=selinux-debug')
    if args.app_launch:
        append += ' openwave.qa=app-launch'
    if args.dns:
        append += ' openwave.qa=dns'
    if args.drawer:
        append += ' openwave.qa=drawer'
    if args.portal:
        append += ' openwave.qa=portal'
    if args.keyboard:
        append += ' openwave.qa=keyboard'
    if args.wifi_module:
        append += ' openwave.qa=wifi-module'
    if args.quickmenu:
        append += ' openwave.qa=quickmenu'
    if args.baseline:
        append += f' openwave.qa=baseline openwave.qa.baseline-warm={max(0, args.baseline_warm)} printk.time=1'
    if args.gallery:
        append += ' openwave.qa=gallery printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    if args.files_transfer:
        append += ' openwave.qa=files-transfer printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    if args.files:
        append += ' openwave.qa=files printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    if args.gapless:
        append += ' openwave.qa=gapless printk.devkmsg=on printk.time=1'
    if args.unarchiver:
        append += ' openwave.qa=unarchiver printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    if args.logger:
        append += ' openwave.qa=logger printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    if args.bluetooth_audio and not args.bluetooth:
        parser.error('--bluetooth-audio requires --bluetooth')
    if args.bluetooth:
        append += (' openwave.qa=bt-audio' if args.bluetooth_audio else ' openwave.qa=bluetooth') + ' printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    diagnostics = None
    if args.diagnostics or args.diagnostics_off:
        from openwave_diagnostics_driver import Driver, free_port, qemu_arguments
        append += ' openwave.qa=diagnostics printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
        if args.diagnostics:
            append += ' openwave.diagnostics=1'
        diagnostics = Driver(free_port(), output, args.diagnostics)
    if args.android_start:
        append += ' openwave.qa=android-start printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
    if args.android_package:
        append += ' openwave.qa=android-package printk.devkmsg=on printk.time=1 sysctl.kernel.printk_ratelimit=0'
        if args.android_switch:
            append += ' openwave.qa.android-switch=1'
    if args.waydroid:
        append += ' openwave.qa=waydroid printk.devkmsg=on printk.time=1'
        append += ' sysctl.kernel.printk_ratelimit=0'
        append += f' openwave.qa.waydroid-wait={max(60, min(1700, args.seconds - 150))}'
    if args.wayland_debug:
        if not args.waydroid:
            parser.error('--wayland-debug requires --waydroid')
        append += ' openwave.qa=wayland-debug'
    if args.android_kmsg:
        if not args.waydroid:
            parser.error('--android-kmsg requires --waydroid')
        append += ' openwave.qa=android-kmsg'
    if args.mount_preflight or (args.waydroid and args.selinux_debug):
        append += ' openwave.qa=mount-preflight'
    if fixture:
        mode = 'browser-ui' if args.browser_ui else 'browser-download' if args.browser_download else 'browser-actions'
        append += ' openwave.qa=' + mode + ' openwave.browser-fixture=' + fixture.url
    if args.power:
        append += ' openwave.qa=' + args.power
    if usb and not args.wifi_module:
        append += ' openwave.qa=wifi-associate' if args.wifi_associate else ' openwave.qa=wifi'
    command = ['qemu-system-x86_64', '-name', 'OpenWave boot validation', '-machine', 'q35',
        *acceleration, '-smp', '4', '-m', '4096' if args.waydroid or args.android_package or args.android_start or args.files_transfer else '3072' if args.gallery else '2048', '-kernel', str(kernel), '-append', append,
        '-drive', f'if=none,id=openwave-root,file={image},format=raw',
        '-device', 'virtio-blk-pci,drive=openwave-root', *([] if args.keep_changes else ['-snapshot']), '-nic',
        'none' if args.late_network else 'user,model=virtio-net-pci' if fixture or args.waydroid or args.android_package or args.android_start or args.files_transfer or args.gallery else 'none',
        '-audiodev', audio_backend + ',id=openwave-audio', '-device', 'virtio-sound-pci,audiodev=openwave-audio',
        '-device', 'virtio-vga-gl,xres=544,yres=960', '-display', 'gtk,gl=on,zoom-to-fit=off',
        '-device', 'virtio-keyboard-pci', '-device', 'qemu-xhci,id=openwave-usb',
        '-device', 'usb-tablet,bus=openwave-usb.0', '-serial', f'file:{output}/serial.log',
        '-monitor', 'none', '-qmp', f'unix:{qmp},server=on,wait=off']
    if args.waydroid or args.android_package or args.android_start:
        command += ['-object', 'rng-random,filename=/dev/urandom,id=openwave-rng',
                    '-device', 'virtio-rng-pci,rng=openwave-rng']
    if usb:
        command += ['-device', usb]
    if diagnostics:
        command += qemu_arguments(diagnostics.port)
    if bluetooth_usb:
        command += ['-device', bluetooth_usb]
    if args.late_network:
        command += ['-netdev', 'user,id=late0', '-device', 'virtio-net-pci,netdev=late0,id=latenic0']
    (output / 'command.json').write_text(json.dumps(command, indent=2) + '\n')
    shutdown = 'exited before deadline'
    with (output / 'host.log').open('w') as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + args.seconds
            if args.keyboard:
                try:
                    drive_keyboard(process, qmp, output, deadline)
                except (OSError, ValueError, RuntimeError) as error:
                    (output / 'keyboard-driver-error.txt').write_text(str(error) + '\n')
            input_done, input_log = set(), []
            if args.late_network:
                def plug():
                    started = time.monotonic()
                    note = []
                    try:
                        while not qmp.exists() and time.monotonic() - started < 10:
                            time.sleep(0.05)
                        qmp_command(qmp, 'set_link', {'name': 'latenic0', 'up': False})
                        note.append(f'link down at {time.monotonic() - started:.2f}s')
                        time.sleep(max(0, args.late_network - (time.monotonic() - started)))
                        qmp_command(qmp, 'set_link', {'name': 'latenic0', 'up': True})
                        note.append(f'link up at {time.monotonic() - started:.2f}s')
                    except (OSError, ValueError, RuntimeError) as error:
                        note.append(f'link control failed: {error}')
                    (output / 'late-network.txt').write_text('\n'.join(note) + '\n')
                import threading
                threading.Thread(target=plug, daemon=True).start()
            try:
                if args.browser_actions or args.browser_ui or args.browser_download or args.android_package or args.files or args.files_transfer or args.gallery or args.gapless or args.unarchiver or args.logger or diagnostics or args.bluetooth or args.android_start or args.waydroid or args.mount_preflight or args.wifi_module or args.quickmenu or args.baseline:
                    while process.poll() is None and time.monotonic() < deadline:
                        serial_path = output / 'serial.log'
                        progress = serial_path.read_text(errors='replace') if serial_path.exists() else ''
                        if diagnostics and 'DIAG_QA READY' in progress:
                            diagnostics.start()
                        if args.waydroid and 'WAYDROID_QA INPUT' in progress:
                            serve_waydroid_input(qmp, progress, input_done, input_log)
                            (output / 'input.json').write_text(json.dumps(input_log, indent=2) + '\n')
                        if ((args.waydroid and 'WAYDROID_QA END enforcing=' in progress)
                            or (args.wifi_module and ('WIFI_MODULE_QA END enforcing=' in progress or 'WIFI_MODULE_QA_FAIL' in progress))
                            or (args.quickmenu and ('QUICKMENU_QA END enforcing=' in progress))
                            or (args.baseline and 'BASELINE END enforcing=' in progress)
                            or (args.browser_ui and ('BROWSER_UI_QA END' in progress))
                            or (args.browser_download and ('BROWSER_DL_QA END' in progress))
                            or (args.android_package and ('ANDROID_PKG_QA END' in progress))
                            or (args.android_start and ('ANDROID_START_QA END' in progress))
                            or (args.files and ('FILES_QA END' in progress))
                            or (args.files_transfer and ('TRANSFER_QA END' in progress))
                            or (args.gallery and ('GALLERY_QA END' in progress))
                            or (args.gapless and ('GAPLESS_QA END' in progress))
                            or (args.unarchiver and ('UNARCHIVER_QA END' in progress))
                            or (args.logger and ('LOGGER_QA END' in progress))
                            or (diagnostics and ('DIAG_QA END' in progress))
                            or (args.bluetooth and ('BLUETOOTH_QA END' in progress or 'BTAUDIO_QA END' in progress))
                            or (args.mount_preflight and
                                'MOUNT_QA_END prerequisites=' in progress)
                            or 'BROWSER_QA_FAIL end-to-end actions' in progress
                            or 'BROWSER_QA PASS download bytes, owner, prompts and web app enforcing=1' in progress):
                            deadline = time.monotonic()
                            break
                        time.sleep(0.25)
                process.wait(timeout=max(0, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                try:
                    qmp_command(qmp, 'screendump', {'filename': str(output / 'screen.ppm')})
                except (OSError, ValueError, RuntimeError) as error:
                    (output / 'screenshot-error.txt').write_text(str(error) + '\n')
                qmp_command(qmp, 'system_powerdown')
                try:
                    process.wait(timeout=55)
                    shutdown = 'QEMU exited after ACPI powerdown request'
                except subprocess.TimeoutExpired:
                    qmp_command(qmp, 'quit')
                    process.wait(timeout=5)
                    shutdown = 'snapshot discarded after shutdown timeout'
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
            qmp.unlink(missing_ok=True)
            if fixture:
                fixture.close()
                (output / 'http-fixture.json').write_text(json.dumps({'url': fixture.url, 'reports': fixture.reports}, indent=2) + '\n')
    unchanged = (hashes['kernel'] == digest(kernel) if args.keep_changes
                 else hashes == {'image': digest(image), 'kernel': digest(kernel)})
    serial = (output / 'serial.log').read_text(errors='replace')
    power_passed = ('POWER_QA confirmation action=poweroff' in serial
        and 'POWER_QA cancellation' in serial
        and 'PID1: Received "poweroff" from FIFO' in serial and 'Power down' in serial
        and 'POWER_QA unauthorized-root-rejected' in serial
        and 'POWER_QA FAIL' not in serial and not 'Kernel panic' in serial) if args.power else None
    if args.power == 'reboot':
        boots = set(re.findall(r'POWER_QA BOOT id=([a-f0-9-]+) action=', serial))
        power_passed = power_passed and len(boots) >= 2 and 'Restarting system' in serial \
            and 'PID1: Received "reboot" from FIFO' in serial \
            and serial.count('OPENWAVE_BOOT_REPORT_END') >= 2
    if args.power:
        states = re.findall(r'POWER_QA BOOT id=[a-f0-9-]+ action=\w+ enforcing=(\d)', serial)
        power_passed = power_passed and bool(states) and all(state == '1' for state in states)
    report = {'inputs': hashes, 'inputs_unchanged': unchanged,
              'exit_code': process.returncode, 'shutdown': shutdown, 'mode': args.mode,
              'guest_powerdown_reported': 'Power down' in serial,
              'kernel_panic': 'Kernel panic' in serial,
              'boot_report_complete': 'OPENWAVE_BOOT_REPORT_END' in serial,
              'portal_requested': args.portal,
              'keyboard_requested': args.keyboard,
              'wifi_module_requested': args.wifi_module,
              'wifi_module_usb_adapter_seen': bool(re.search(r'WIFI_MODULE_QA STATE loaded.*adapter= true', serial)) if args.wifi_module else None,
              'wifi_module_passed': ('WIFI_MODULE_QA PASS Wi-Fi registry module loaded, unloaded and reloaded' in serial
                  and 'WIFI_MODULE_QA PASS Bluetooth registry module loaded as the second tab' in serial
                  and 'WIFI_MODULE_QA PASS General registry module loaded as the third tab' in serial
                  and 'WIFI_MODULE_QA_FAIL' not in serial
                  and 'WIFI_MODULE_QA END enforcing=1' in serial) if args.wifi_module else None,
              'baseline_requested': args.baseline,
              'baseline_complete': ('BASELINE END enforcing=1' in serial) if args.baseline else None,
              'quickmenu_requested': args.quickmenu,
              'quickmenu_passed': ('QUICKMENU_QA PASS Quick Menu loaded its applets, opened and switched appearance' in serial
                  and 'QUICKMENU_QA SETTINGS PASS Settings listed the Quick Menu applets' in serial
                  and 'QUICKMENU_QA SETTINGS APPEARANCE PASS' in serial
                  and 'PASS Settings persisted preferences through appd' in serial
                  and 'QUICKMENU_QA_FAIL' not in serial
                  and 'QUICKMENU_QA END enforcing=1' in serial) if args.quickmenu else None,
              'browser_actions_requested': args.browser_actions,
              'browser_actions_passed': ('BROWSER_QA PASS download bytes, owner, prompts and web app enforcing=1' in serial
                  and 'BROWSER_QA_FAIL' not in serial
                  and len(fixture.reports) >= 2
                  and any(report.get('stored') == ['stored'] for report in fixture.reports[:-1])
                  and fixture.reports[-1].get('stored') == ['null']) if fixture else None,
              'unarchiver_requested': args.unarchiver,
              'unarchiver_passed': ('UNARCHIVER_QA PASS Unarchiver checks complete' in serial
                  and 'UNARCHIVER_QA_FAIL' not in serial and 'UNARCHIVER_QA END enforcing=1' in serial) if args.unarchiver else None,
              'gapless_requested': args.gapless,
              'gapless_passed': ('GAPLESS_QA PASS Gapless install and launch complete' in serial
                  and 'GAPLESS_QA_FAIL' not in serial and 'GAPLESS_QA END enforcing=1' in serial) if args.gapless else None,
              'logger_requested': args.logger,
              'logger_passed': ('LOGGER_QA PASS Logger checks complete' in serial
                  and 'LOGGER_QA_FAIL' not in serial and 'LOGGER_QA END enforcing=1' in serial) if args.logger else None,
              'bluetooth_requested': bool(args.bluetooth),
              'bluetooth_passed': (('BTAUDIO_QA PASS Bluetooth audio checks complete' in serial and 'BTAUDIO_QA_FAIL' not in serial)
                  if args.bluetooth_audio else ('BLUETOOTH_QA PASS Bluetooth checks complete' in serial
                  and 'BLUETOOTH_QA_FAIL' not in serial and 'BLUETOOTH_QA END enforcing=1' in serial)) if args.bluetooth else None,
              'diagnostics_requested': args.diagnostics or args.diagnostics_off,
              'diagnostics_passed': (diagnostics.finish()
                  and ('DIAG_QA PASS diagnostic bridge checks complete' in serial)
                  and 'DIAG_QA_FAIL' not in serial and 'DIAG_QA END enforcing=1' in serial) if diagnostics else None,
              'gallery_passed': ('GALLERY_QA SEEN GALLERY_QA DONE' in serial and 'GALLERY_QA SEEN GALLERY_QA FAIL' not in serial
                  and 'GALLERY_QA_FAIL' not in serial and 'GALLERY_QA END enforcing=1' in serial) if args.gallery else None,
              'files_transfer_passed': ('TRANSFER_QA SEEN TRANSFER_QA DONE' in serial and 'TRANSFER_QA SEEN TRANSFER_QA FAIL' not in serial
                  and 'TRANSFER_QA_FAIL' not in serial and 'TRANSFER_QA END enforcing=1' in serial) if args.files_transfer else None,
              'files_requested': args.files,
              'files_passed': ('FILES_QA PASS Files Locations and Trash complete' in serial
                  and 'FILES_QA_FAIL' not in serial and 'FILES_QA END enforcing=1' in serial) if args.files else None,
              'android_start_requested': args.android_start,
              'android_start_passed': ('ANDROID_START_QA PASS Android start complete' in serial
                  and 'ANDROID_START_QA_FAIL' not in serial and 'ANDROID_START_QA END enforcing=1' in serial) if args.android_start else None,
              'android_package_requested': args.android_package,
              'android_package_passed': ('ANDROID_PKG_QA PASS package lifecycle complete' in serial
                  and 'ANDROID_PKG_QA_FAIL' not in serial
                  and 'ANDROID_PKG_QA END enforcing=1' in serial) if args.android_package else None,
              'browser_download_requested': args.browser_download,
              'browser_download_passed': ('BROWSER_DL_QA PASS downloads complete' in serial
                  and 'BROWSER_DL_QA_FAIL' not in serial
                  and 'BROWSER_DL_QA END' in serial) if args.browser_download else None,
              'browser_ui_requested': args.browser_ui,
              'browser_ui_passed': ('BROWSER_UI_QA PASS walkthrough complete' in serial
                  and 'BROWSER_UI_QA_FAIL' not in serial
                  and 'BROWSER_UI_QA END' in serial) if args.browser_ui else None,
              'keyboard_passed': ('KEYBOARD_QA PASS hardware keyboard in Ocean and Settings enforcing=1' in serial
                  and 'KEYBOARD_QA_PASS shell hardware text/editing' in serial
                  and 'KEYBOARD_QA_PASS client hardware text/editing' in serial
                  and 'KEYBOARD_QA_FAIL' not in serial
                  and 'failed to create compose table' not in serial
                  and not (output / 'keyboard-driver-error.txt').exists()) if args.keyboard else None,
              'dns_requested': args.dns,
              'dns_passed': ('DNS_QA_PASS' in serial and 'DNS_QA_FAIL' not in serial) if args.dns else None,
              'power_requested': args.power,
              'power_passed': power_passed,
              'usb_wifi_requested': args.usb_wifi,
              'usb_wifi_passed': ('WIFI_QA PASS real USB adapter, NetworkManager and scan' in serial
                  and 'WIFI_SETTINGS_QA_PASS' in serial
                  and 'WIFI_SETTINGS_QA unregistered session process rejected' in serial
                  and 'WIFI_SETTINGS_QA_FAIL' not in serial) if usb and not args.wifi_module else None,
              'portal_passed': ('PORTAL_SMOKE PASS Settings wallpaper end-to-end' in serial) if args.portal else None,
              'app_launch_requested': args.app_launch,
              'app_launch_passed': ('APP_SMOKE PASS confined live app launched through Ocean' in serial)
                  if args.app_launch else None,
              'app_control_passed': None}
    if args.app_launch:
        from openwave_app_control_report import evaluate as evaluate_control
        control = evaluate_control(serial)
        report['app_control_passed'] = control['passed']
        (output / 'app-control.json').write_text(json.dumps(control, indent=2) + '\n')
    if args.wifi_associate:
        report['usb_wifi_passed'] = 'WIFI_ASSOC PASS associated, DHCP and DNS' in serial and 'WIFI_ASSOC FAIL' not in serial
        report['wifi_association_requested'] = True
    if args.mount_preflight:
        from openwave_mount_preflight_report import evaluate as evaluate_mount
        mount_preflight = evaluate_mount(serial)
        report['mount_preflight_requested'] = True
        report['mount_preflight_passed'] = mount_preflight['preflight_passed']
        (output / 'mount-preflight.json').write_text(
            json.dumps(mount_preflight, indent=2) + '\n')
    if args.selinux_debug:
        from openwave_selinux_avc_report import analyze_avcs
        avcs = analyze_avcs(serial)
        if args.mount_preflight:
            debug_complete = (
                mount_preflight['diagnostics_complete']
                and not mount_preflight['enforcing']
                and 'MOUNT_QA_BEGIN enforcing=0' in serial
                and 'MOUNT_QA_END prerequisites=' in serial
                and unchanged and 'Kernel panic' not in serial
            )
        else:
            debug_complete = (
                'WAYDROID_QA BEGIN enforcing=0' in serial
                and 'WAYDROID_QA END enforcing=0' in serial
                and unchanged and 'Kernel panic' not in serial
            )
        report['selinux_debug_requested'] = True
        report['selinux_debug_capture_complete'] = debug_complete
        report['release_ready'] = False
        report['mount_operations_passed'] = False
        (output / 'selinux-avc-debug.json').write_text(
            json.dumps({'schema': 1, 'mode': 'permissive-diagnostic',
                        'capture_complete': debug_complete,
                        'release_ready': False,
                        'avc_summary': avcs}, indent=2) + '\n')
    if args.waydroid:
        from openwave_waydroid_report import evaluate
        waydroid = evaluate(serial)
        report['waydroid_requested'] = True
        report['waydroid_framework_passed'] = waydroid['framework_passed'] and not args.android_kmsg
        report['diagnostic_policy_run'] = bool(args.android_kmsg)
        if args.selinux_debug:
            report['waydroid_permissive_stages'] = waydroid['stages']
        (output / 'waydroid.json').write_text(json.dumps(waydroid, indent=2) + '\n')
        from openwave_waydroid_report import extract_screenshots
        shots = extract_screenshots(serial)
        if shots:
            (output / 'screenshots').mkdir(exist_ok=True)
        for shot in shots:
            if shot['jpeg']:
                (output / 'screenshots' / f"{shot['name']}.jpg").write_bytes(shot.pop('jpeg'))
            else:
                shot.pop('jpeg')
        report['waydroid_screenshots'] = shots
    (output / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    if not unchanged or process.returncode != 0 or (args.app_launch and (not report['app_launch_passed'] or not report['app_control_passed'])) or (args.portal and not report['portal_passed']) \
        or (args.dns and not report['dns_passed']) \
        or (args.keyboard and not report['keyboard_passed']) \
        or (args.wifi_module and not report['wifi_module_passed']) \
        or (args.quickmenu and not report['quickmenu_passed']) \
        or (args.baseline and not report['baseline_complete']) \
        or (args.browser_actions and not report['browser_actions_passed']) \
        or (args.browser_ui and not report['browser_ui_passed']) \
        or (args.browser_download and not report['browser_download_passed']) \
        or (args.android_package and not report['android_package_passed']) \
        or (args.android_start and not report['android_start_passed']) \
        or (args.files and not report['files_passed']) \
        or (args.files_transfer and not report['files_transfer_passed']) \
        or (args.gallery and not report['gallery_passed']) \
        or (args.gapless and not report['gapless_passed']) \
        or (args.unarchiver and not report['unarchiver_passed']) \
        or (args.logger and not report['logger_passed']) \
        or (diagnostics and not report['diagnostics_passed']) \
        or (args.bluetooth and not report['bluetooth_passed']) \
        or (args.waydroid and not args.selinux_debug and not report['waydroid_framework_passed']) \
        or (args.mount_preflight and not args.selinux_debug and not report['mount_preflight_passed']) \
        or (args.selinux_debug and not report['selinux_debug_capture_complete']) \
        or (args.power and not report['power_passed']) or (usb and not args.wifi_module and not report['usb_wifi_passed']):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
