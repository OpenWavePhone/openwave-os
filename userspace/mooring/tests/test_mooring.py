#!/usr/bin/python3
"""Tests for Mooring. They need no root: fakeroot stands in for it, and the devices are made up."""
import os, pathlib, shutil, stat, subprocess, sys, tempfile, unittest

HERE = pathlib.Path(__file__).resolve().parent
FLAGS = ['-std=gnu11', '-Wall', '-Wextra', '-Werror', '-g', '-fsanitize=address,undefined']


class Mooring(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.plain, cls.test = f'{cls.build.name}/mooring', f'{cls.build.name}/mooring-test'
        compiler = os.environ.get('CC', 'clang-21')
        # fakeroot has to be loaded first, which the address checker doesn't allow, so that one is for the lists only
        subprocess.run([compiler, *FLAGS, '-o', cls.plain, HERE.parent / 'mooring.c'], check=True)
        subprocess.run([compiler, *FLAGS[:4], '-DMOORING_TEST', '-o', cls.test, HERE.parent / 'mooring.c'], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.folder = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.folder)
        self.sys, self.dev = self.folder / 'sys', self.folder / 'dev'
        for kind in ('char', 'block'):
            (self.sys / 'dev' / kind).mkdir(parents=True)
        self.dev.mkdir()

    def device(self, kind, number, name, **more):
        major, minor = number.split(':')
        lines = [f'MAJOR={major}', f'MINOR={minor}'] + ([f'DEVNAME={name}'] if name else [])
        (self.sys / 'dev' / kind / number).mkdir(exist_ok=True)
        (self.sys / 'dev' / kind / number / 'uevent').write_text('\n'.join(lines + [f'{k}={v}' for k, v in more.items()]) + '\n')

    def run_all(self, *steps):
        """Runs the steps as one fakeroot session, and returns what is in the folder afterwards."""
        script = [f'{self.test} fill' if step == 'fill' else step for step in steps]
        listing = f"find {self.dev} -mindepth 1 -printf '%y %m %U:%G %P ' -exec stat -c '%Hr:%Lr' {{}} \\;"
        result = subprocess.run(['fakeroot', 'sh', '-c', '\n'.join(script + [listing])], text=True, capture_output=True,
                                env=dict(os.environ, MOORING_SYS=str(self.sys), MOORING_DEV=str(self.dev), LC_ALL='C'))
        self.said = result.stderr
        found = {}
        for line in result.stdout.splitlines():
            kind, mode, owner, name, number = line.split(' ')
            found[name] = (kind, mode, owner, number)
        return found

    def message(self, action, name, number, block=False, **more):
        major, minor = number.split(':')
        fields = [f'{action}@/devices/x', f'ACTION={action}', 'DEVPATH=/devices/x', f'SUBSYSTEM={"block" if block else "misc"}',
                  f'MAJOR={major}', f'MINOR={minor}', f'DEVNAME={name}'] + [f'{k}={v}' for k, v in more.items()]
        path = self.folder / f'message{len(list(self.folder.iterdir()))}'
        path.write_bytes(b''.join(field.encode() + b'\0' for field in fields))
        return f'{self.test} message < {path}'

    def test_every_device_of_this_computer_is_listed_as_the_kernel_made_it(self):
        listed = subprocess.run([self.plain, 'list'], text=True, capture_output=True, check=True).stdout.splitlines()
        self.assertGreater(len(listed), 50)
        wrong = []
        for line in listed:
            kind, mode, owner, number, name = line.split(' ', 4)
            try:
                now = os.lstat(f'/dev/{name}')
            except FileNotFoundError:
                wrong.append(f'{name} is not in /dev')
                continue
            here = 'b' if stat.S_ISBLK(now.st_mode) else 'c' if stat.S_ISCHR(now.st_mode) else '?'
            if (here, f'{os.major(now.st_rdev)}:{os.minor(now.st_rdev)}') != (kind, number):
                wrong.append(line)
        self.assertEqual(wrong, [])
        # and the other way round: nothing in the kernel's own /dev is missing from the list
        # apart from files for drivers that aren't loaded yet, which systemd makes from the list of kernel modules
        later = {line.split()[1] for line in open(f'/lib/modules/{os.uname().release}/modules.devname') if line[0] != '#'}
        names, missing = {line.split(' ', 4)[4] for line in listed} | later, []
        for folder, inside, files in os.walk('/dev'):
            inside[:] = [name for name in inside if os.lstat(f'{folder}/{name}').st_dev == os.lstat('/dev').st_dev]
            for name in files:
                path = f'{folder}/{name}'
                if stat.S_IFMT(os.lstat(path).st_mode) in (stat.S_IFCHR, stat.S_IFBLK) and path[5:] not in names:
                    missing.append(path)
        self.assertEqual(missing, [])

    def test_names_numbers_modes_and_owners(self):
        self.device('char', '1:3', 'null', DEVMODE='0666')
        self.device('char', '13:64', 'input/event0')
        self.device('char', '10:200', 'net/tun', DEVMODE='0660', DEVUID='7', DEVGID='9')
        self.device('block', '253:0', 'vda')
        self.device('char', '99:0', '')  # a device without a name has no file
        self.assertEqual(self.run_all('fill'), {
            'null': ('c', '666', '0:0', '1:3'), 'input': ('d', '755', '0:0', '0:0'), 'input/event0': ('c', '600', '0:0', '13:64'),
            'net': ('d', '755', '0:0', '0:0'), 'net/tun': ('c', '660', '7:9', '10:200'), 'vda': ('b', '600', '0:0', '253:0')})
        self.assertEqual(self.said, '')

    def test_a_second_look_keeps_what_udev_changed(self):
        self.device('char', '226:0', 'dri/card0')
        self.assertEqual(self.run_all('fill', f'chmod 660 {self.dev}/dri/card0', f'chown 0:44 {self.dev}/dri/card0', 'fill')['dri/card0'],
                         ('c', '660', '0:44', '226:0'))

    def test_a_file_with_the_wrong_number_is_replaced(self):
        self.device('char', '5:1', 'console')
        self.assertEqual(self.run_all(f'mknod {self.dev}/console c 1 3', 'fill')['console'], ('c', '600', '0:0', '5:1'))

    def test_names_cannot_leave_dev(self):
        for number, name in enumerate(('../out', '/out', 'a/../../out', '..', '.', 'a//b', 'a/')):
            self.device('char', f'60:{number}', name)
        self.assertEqual(self.run_all('fill'), {})
        self.assertEqual(self.said.count('refusing'), 7)
        self.assertFalse((self.folder / 'out').exists())

    def test_devices_come_and_go(self):
        self.assertEqual(self.run_all(self.message('add', 'bus/usb/001/002', '189:1'), self.message('add', 'sda', '8:0', True)),
                         {'bus': ('d', '755', '0:0', '0:0'), 'bus/usb': ('d', '755', '0:0', '0:0'), 'bus/usb/001': ('d', '755', '0:0', '0:0'),
                          'bus/usb/001/002': ('c', '600', '0:0', '189:1'), 'sda': ('b', '600', '0:0', '8:0')})
        shutil.rmtree(self.dev), self.dev.mkdir()
        self.assertEqual(self.run_all(self.message('add', 'bus/usb/001/002', '189:1'), self.message('remove', 'bus/usb/001/002', '189:1')), {})

    def test_a_late_goodbye_does_not_remove_the_next_device(self):
        self.assertEqual(self.run_all(self.message('add', 'ttyUSB0', '188:7'), self.message('remove', 'ttyUSB0', '188:0')),
                         {'ttyUSB0': ('c', '600', '0:0', '188:7')})

    def test_only_a_new_device_is_announced_again(self):
        (self.sys / 'devices/x').mkdir(parents=True)
        again = self.sys / 'devices/x/uevent'
        again.write_text('')
        add = self.message('add', 'video0', '81:0')
        self.run_all(add)
        self.assertEqual(again.read_text(), 'add')
        shutil.rmtree(self.dev), self.dev.mkdir()
        again.write_text('')
        self.run_all(f'mknod {self.dev}/video0 c 81 0', add)
        self.assertEqual(again.read_text(), '')

    def test_the_mark_for_udev_is_a_socket_and_stays_when_there_is_one(self):
        run = self.folder / 'run'
        run.mkdir()
        for _ in range(2):
            made = subprocess.run([self.test, 'mark', run], text=True, capture_output=True, check=True)
            self.assertEqual(made.stderr, '')
            self.assertTrue(stat.S_ISSOCK((run / 'udev/control').lstat().st_mode))

    def test_words_that_make_no_sense(self):
        for words in ([], ['fill'], ['nonsense']):
            self.assertEqual(subprocess.run([self.plain, *words], capture_output=True).returncode, 2)


if __name__ == '__main__':
    unittest.main()
