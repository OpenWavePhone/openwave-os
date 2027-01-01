"""Verify display selection and VNC port forwarding without launching a VM."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parents[2]


class QemuRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.tools = self.root / 'tools'
        self.tools.mkdir()
        self.log = self.root / 'qemu-args.json'
        qemu = self.tools / 'qemu-system-x86_64'
        qemu.write_text(f'#!{sys.executable}\n' + '''import json, os, sys
args = sys.argv[1:]
if args == ['-device', 'help']:
    print('name "virtio-vga-gl"')
elif args == ['-display', 'help']:
    print('gtk\\nsdl\\negl-headless')
elif args == ['-accel', 'help']:
    print('tcg')
else:
    with open(os.environ['QEMU_ARGS_LOG'], 'w') as log:
        json.dump(args, log)
''')
        qemu.chmod(0o755)
        qemu_img = self.tools / 'qemu-img'
        qemu_img.write_text('#!/bin/sh\nexit 0\n')
        qemu_img.chmod(0o755)
        self.kernel = self.root / 'bzImage'
        self.image = self.root / 'disk.img'
        self.kernel.touch()
        self.image.touch()
        self.env = {key: value for key, value in os.environ.items()
                    if not key.startswith('OPENWAVE_QEMU_')}
        self.env.update(PATH=str(self.tools) + os.pathsep + self.env['PATH'],
                        QEMU_BIN=str(qemu), QEMU_ARGS_LOG=str(self.log),
                        OPENWAVE_QEMU_VNC_HOST='127.0.0.1', OPENWAVE_QEMU_ARCH='x86_64')

    def command(self, *args, include_kernel=True):
        command = [str(ROOT / 'run-openwave'), '--root', str(self.root)]
        if include_kernel:
            command.extend(['--kernel', str(self.kernel)])
        command.extend(['--image', str(self.image),
                               '--usb-wifi', 'none', '--usb-bluetooth', 'none',
                               '--audio-backend', 'none', *args, 'run'])
        return subprocess.run(command, env=self.env, capture_output=True, text=True)

    def test_window_and_alias_disable_vnc(self):
        for flag in ('--window', '--qemu-window'):
            with self.subTest(flag=flag):
                result = self.command(flag)
                self.assertEqual(result.returncode, 0, result.stderr)
                args = json.loads(self.log.read_text())
                self.assertNotIn('-vnc', args)
                self.assertEqual(args[args.index('-display') + 1], 'gtk,gl=on,zoom-to-fit=off')

    def test_vnc_ports_translate_to_display_numbers(self):
        for port in (5900, 5901, 65535):
            with self.subTest(port=port):
                result = self.command('--vnc', '--vnc-port', str(port))
                self.assertEqual(result.returncode, 0, result.stderr)
                args = json.loads(self.log.read_text())
                self.assertEqual(args[args.index('-vnc') + 1], f'127.0.0.1:{port - 5900}')
                self.assertEqual(args[args.index('-display') + 1], 'egl-headless')

    def test_default_and_legacy_modes_remain_supported(self):
        result = self.command()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('-vnc', json.loads(self.log.read_text()))
        result = self.command('--vnc-host', 'none')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn('-vnc', json.loads(self.log.read_text()))

    def test_raw_and_qcow2_image_formats_are_explicit_in_qemu_drive(self):
        for image_format in ('raw', 'qcow2'):
            with self.subTest(image_format=image_format):
                result = self.command('--image-format', image_format)
                self.assertEqual(result.returncode, 0, result.stderr)
                args = json.loads(self.log.read_text())
                drive = args[args.index('-drive') + 1]
                self.assertIn(f'file={self.image},format={image_format}', drive)

    def test_unknown_image_format_fails_before_qemu(self):
        result = self.command('--image-format', 'auto')
        self.assertEqual(result.returncode, 2)
        self.assertIn('Unsupported image format', result.stderr)
        self.assertFalse(self.log.exists())

    def test_default_kernel_is_reference_build(self):
        default_kernel = self.root / 'out/linux/arch/x86/boot/bzImage'
        default_kernel.parent.mkdir(parents=True)
        default_kernel.touch()
        result = self.command(include_kernel=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        args = json.loads(self.log.read_text())
        self.assertEqual(args[args.index('-kernel') + 1], str(default_kernel))

    def test_without_an_architecture_the_guest_matches_this_computer(self):
        del self.env['OPENWAVE_QEMU_ARCH']
        for machine, console in (('x86_64', 'ttyS0'), ('aarch64', 'ttyAMA0'), ('riscv64', 'ttyS0')):
            with self.subTest(machine=machine):
                uname = self.tools / 'uname'
                uname.write_text(f'#!/bin/sh\necho {machine}\n')
                uname.chmod(0o755)
                result = self.command()
                self.assertEqual(result.returncode, 0, result.stderr)
                args = json.loads(self.log.read_text())
                self.assertIn(f'console={console},', args[args.index('-append') + 1])

    def test_kernel_and_disks_come_from_the_build_folder(self):
        for arch, folder, image in (('x86_64', 'openwave', 'arch/x86/boot/bzImage'),
                                    ('aarch64', 'openwave-aarch64', 'arch/arm64/boot/Image')):
            with self.subTest(arch=arch):
                build = self.root / 'out' / folder
                files = [build / 'kernel/build' / image, build / 'disk/system.img', build / 'disk/userdata.img']
                for path in files:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.touch()
                command = [str(ROOT / 'run-openwave'), '--root', str(self.root), '--arch', arch, '--usb-wifi', 'none',
                           '--usb-bluetooth', 'none', '--audio-backend', 'none', 'run']

                def paths():
                    result = subprocess.run(command, env=self.env, capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    return json.loads(self.log.read_text())

                args = paths()
                self.assertEqual(args[args.index('-kernel') + 1], str(files[0]))
                self.assertTrue(all(any(str(path) in value for value in args) for path in files[1:]), args)
                default = self.root / 'out/linux' / image
                default.parent.mkdir(parents=True)
                default.touch()
                disk = self.root / 'out/disk/system.img'
                disk.parent.mkdir(parents=True, exist_ok=True)
                disk.touch()
                args = paths()
                self.assertEqual(args[args.index('-kernel') + 1], str(default))
                self.assertTrue(any(str(disk) in value for value in args), args)
                self.assertFalse(any(str(build) in value for value in args), args)

    def arm64(self, devices):
        qemu = self.tools / 'qemu-system-aarch64'
        text = (self.tools / 'qemu-system-x86_64').read_text()
        qemu.write_text(text.replace('name "virtio-vga-gl"', devices))
        qemu.chmod(0o755)
        del self.env['QEMU_BIN']
        kernel = self.root / 'out/linux/arch/arm64/boot/Image'
        kernel.parent.mkdir(parents=True)
        kernel.touch()
        result = self.command('--arch', 'aarch64', include_kernel=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        args = json.loads(self.log.read_text())
        self.assertEqual(args[args.index('-kernel') + 1], str(kernel))
        self.assertTrue(args[args.index('-machine') + 1].startswith('virt'))
        self.assertIn('console=ttyAMA0,115200', args[args.index('-append') + 1])
        self.assertIn(' rootdelay=2', args[args.index('-append') + 1])
        self.assertIn('-vnc', args)
        return args

    def test_arm64_guest_uses_the_virt_board(self):
        args = self.arm64(r'name "virtio-gpu-gl-pci"\nname "virtio-gpu-pci"')
        self.assertTrue(any(value.startswith('virtio-gpu-gl-pci,') for value in args))
        self.assertEqual(args[args.index('-display') + 1], 'egl-headless')

    def test_arm64_guest_without_virgl_renders_in_software(self):
        args = self.arm64('name "virtio-gpu-pci"')
        self.assertTrue(any(value.startswith('virtio-gpu-pci,') for value in args))

    def test_arm64_window_goes_through_x11_on_a_wayland_desktop(self):
        qemu = self.tools / 'qemu-system-aarch64'
        text = Path(self.env.pop('QEMU_BIN')).read_text().replace('virtio-vga-gl', 'virtio-gpu-gl-pci')
        qemu.write_text(text.replace('json.dump(args, log)', "json.dump(os.environ.get('GDK_BACKEND'), log)"))
        qemu.chmod(0o755)
        for name in ('GDK_BACKEND', 'WAYLAND_DISPLAY', 'DISPLAY'):
            self.env.pop(name, None)
        for settings, expected in (({'WAYLAND_DISPLAY': 'wayland-0', 'DISPLAY': ':0'}, 'x11'),
                                   ({'WAYLAND_DISPLAY': 'wayland-0'}, None),
                                   ({'WAYLAND_DISPLAY': 'wayland-0', 'DISPLAY': ':0', 'GDK_BACKEND': 'wayland'}, 'wayland')):
            with self.subTest(settings=settings):
                environment = self.env
                self.env = {**environment, **settings}
                result = self.command('--arch', 'aarch64', '--window')
                self.env = environment
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(self.log.read_text()), expected)

    def test_unknown_processor_fails_before_qemu(self):
        result = self.command('--arch', 'riscv64')
        self.assertEqual(result.returncode, 2)
        self.assertFalse(self.log.exists())

    def runner(self, *args, machine='aarch64', ready=True, installed=True, built=True, builds=True, **variables):
        """Runs run-openwave with a TestScreen that only writes down what it was asked for. Returns that and the result."""
        said = self.root / 'testscreen.json'
        said.unlink(missing_ok=True)
        self.log.unlink(missing_ok=True)
        source = self.root / 'platform/testscreen'
        program = self.root / 'out/openwave-aarch64/testscreen/bin/testscreen'
        for folder in (source / 'src', source / 'window', program.parent):
            folder.mkdir(parents=True, exist_ok=True)
        (source / 'CMakeLists.txt').touch()
        made = self.root / 'made'
        made.write_text(f'''#!/usr/bin/python3
import json, os, sys
if sys.argv[1:] == ['check']:
    print('' if {ready} else 'TestScreen needs: a kernel')
    sys.exit({int(not ready)})
json.dump([os.environ.get('OPENWAVE_BUILD'), *sys.argv[1:]], open({str(said)!r}, 'w'))
''')
        made.chmod(0o755)
        script = source / 'parts.sh'
        script.write_text(f'#!/bin/sh\necho "builds $*"\n' + (f'cp {made} {program}\n' if builds else 'exit 1\n'))
        script.chmod(0o755)
        program.unlink(missing_ok=True)
        if built:
            shutil.copy(made, program)
        if not installed:
            script.unlink()
        for name, text in (('uname', f'echo {machine}'),
                           ('qemu-system-aarch64', f'exec {self.tools}/qemu-system-x86_64 "$@"')):
            (self.tools / name).write_text(f'#!/bin/sh\n{text}\n')
            (self.tools / name).chmod(0o755)
        build = self.root / 'out/openwave-aarch64'
        for path in ('kernel/build/arch/arm64/boot/Image', 'disk/system.img', 'disk/userdata.img'):
            (build / path).parent.mkdir(parents=True, exist_ok=True)
            (build / path).touch()
        env = {key: value for key, value in self.env.items()
               if not key.startswith('OPENWAVE_') and key != 'QEMU_BIN'} | {'OPENWAVE_ROOT': str(self.root)} | variables
        result = subprocess.run([str(ROOT / 'run-openwave'), *args], env=env, capture_output=True, text=True)
        return (json.loads(said.read_text()) if said.exists() else None), result

    def test_testscreen_is_what_starts_on_arm64(self):
        build = str(self.root / 'out/openwave-aarch64')
        for args, wanted in (
                ([], []), (['run'], []), (['--diagnostics'], ['--diagnostics=2323']),
                (['--diagnostics', '--diagnostics-port', '4000', 'run'], ['--diagnostics=4000']),
                (['--memory', '1500', '--cpus', '2', '--resolution', '720x1280', '--append', 'a b --c'],
                 ['--memory=1500', '--cpus=2', '--resolution=720x1280', '--append=a b --c']),
                (['--keep-data', '--openwave-kernel', '--silent', '--no-window'],
                 ['--keep-data', '--openwave-kernel', '--silent', '--no-window'])):
            with self.subTest(args=args):
                asked, result = self.runner(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(asked, [build, 'start', *wanted])
                self.assertFalse(self.log.exists())

    def test_testscreen_is_built_when_it_has_to_be(self):
        self.assertNotIn('builds', self.runner()[1].stderr)
        asked, result = self.runner(built=False)
        self.assertIn('builds testscreen', result.stderr)
        self.assertEqual(asked[1:], ['start'])
        later = self.root / 'platform/testscreen/src/new.cpp'
        later.parent.mkdir(parents=True, exist_ok=True)
        later.touch()
        os.utime(later, (time.time() + 60, time.time() + 60))
        self.assertIn('builds testscreen', self.runner('off')[1].stderr)
        later.unlink()
        asked, result = self.runner(built=False, builds=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('TestScreen could not be built', result.stderr)
        self.assertTrue(self.log.exists())
        for args in (['--runner', 'testscreen'], ['off']):
            self.assertEqual(self.runner(*args, built=False, builds=False)[1].returncode, 1)
        result = self.runner('off', built=False, installed=False)[1]
        self.assertEqual(result.returncode, 1)
        self.assertIn('git submodule update --init platform/testscreen', result.stderr)

    def test_an_option_wins_over_a_variable_for_testscreen(self):
        asked, result = self.runner('--cpus', '2', OPENWAVE_QEMU_CPUS='3', OPENWAVE_QEMU_MEMORY='1200')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(asked[2:], ['--memory=1200', '--cpus=3', '--cpus=2'])

    def test_testscreen_words(self):
        for args in (['off'], ['call', '+1555', '5'], ['text', '+1555', 'Hello there --window']):
            with self.subTest(args=args):
                self.assertEqual(self.runner(*args)[0][1:], args)

    def test_plain_qemu_when_something_asks_for_it(self):
        quiet = ['--usb-wifi', 'none', '--usb-bluetooth', 'none', '--audio-backend', 'none', '--vnc-host', '127.0.0.1']
        for args, more in ((quiet, {}), (['--runner', 'qemu', *quiet], {}), (['--runner', 'qemu'], {}),
                           ([], {'OPENWAVE_RUNNER': 'qemu'}), (['--window'], {}), ([], {'OPENWAVE_QEMU_VNC_HOST': 'none'}),
                           ([], {'installed': False})):
            with self.subTest(args=args, more=more):
                asked, result = self.runner(*args, **more)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIsNone(asked)
                self.assertTrue(self.log.exists())

    def test_other_computers_get_plain_qemu(self):
        kernel = self.root / 'out/linux/arch/x86/boot/bzImage'
        kernel.parent.mkdir(parents=True)
        kernel.touch()
        asked, result = self.runner('--image', str(self.image), machine='x86_64')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIsNone(asked)
        self.assertTrue(self.log.exists())

    def test_without_its_parts_testscreen_says_so(self):
        asked, result = self.runner(ready=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('TestScreen needs: a kernel', result.stderr)
        self.assertIn('Starting plain QEMU instead', result.stderr)
        self.assertTrue(self.log.exists())
        for args in (['--runner', 'testscreen'], ['--keep-data'], ['check']):
            with self.subTest(args=args):
                asked, result = self.runner(*args, ready=False)
                self.assertEqual(result.returncode, 1)
                self.assertFalse(self.log.exists())
        self.assertEqual(self.runner('check')[1].returncode, 0)

    def test_options_of_both_at_once_are_refused(self):
        for args in (['--keep-data', '--vnc'], ['--runner', 'testscreen', '--vnc'], ['--runner', 'qemu', '--silent'],
                     ['--runner', 'other'], ['--runner']):
            with self.subTest(args=args):
                asked, result = self.runner(*args)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertFalse(self.log.exists() or asked)

    def test_guest_can_restart_without_exiting_qemu(self):
        result = self.command('--vnc')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn('-no-reboot', json.loads(self.log.read_text()))

    def test_conflicting_modes_fail_before_launch(self):
        for flags in (('--window', '--vnc'), ('--vnc', '--qemu-window')):
            with self.subTest(flags=flags):
                result = self.command(*flags)
                self.assertEqual(result.returncode, 2)
                self.assertIn('Choose either', result.stderr)
                self.assertFalse(self.log.exists())

    def test_invalid_or_missing_port_fails_before_launch(self):
        for value in ('5899', '65536', '0', 'abc', ''):
            with self.subTest(value=value):
                result = self.command('--vnc', '--vnc-port', value)
                self.assertEqual(result.returncode, 2)
                self.assertFalse(self.log.exists())
        result = self.command('--vnc-port')
        self.assertEqual(result.returncode, 2)
        self.assertIn('Missing value', result.stderr)

    def test_incompatible_backend_fails_before_launch(self):
        for flags in (('--window', '--display', 'egl-headless'),
                      ('--vnc', '--display', 'gtk,gl=on')):
            with self.subTest(flags=flags):
                result = self.command(*flags)
                self.assertEqual(result.returncode, 2)
                self.assertFalse(self.log.exists())


if __name__ == '__main__':
    unittest.main()
