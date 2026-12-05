#!/usr/bin/env python3
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import urllib.parse
import unittest

ROOT = Path(__file__).resolve().parents[3]
SYSROOT = ROOT / 'toolchain/sysroot/x86_64-unknown-openwave'
BINARY = Path(os.environ.get('OPENWAVE_TRASH', ROOT / 'out/userspace-x86_64-unknown-openwave/OceanFiles/openwave-trash'))
LIBRARIES = ':'.join(str(SYSROOT / part) for part in ('lib64', 'usr/lib64', 'usr/lib'))
HOME = '/Data/Users/tester'


class TrashTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(dir=ROOT / 'out')
        base = Path(self.temporary.name)
        self.home = base / 'home'
        self.android = base / 'android'
        for part in (self.home / 'Pictures', self.home / 'AndroidData', self.android / 'DCIM'):
            part.mkdir(parents=True)

    def tearDown(self):
        self.temporary.cleanup()

    def run_helper(self, action, records, home=HOME):
        payload = b''.join(record.encode() + b'\0' for record in records)
        result = subprocess.run(
            ['bwrap', '--unshare-user', '--tmpfs', '/', '--ro-bind', str(SYSROOT), str(SYSROOT), '--ro-bind', str(BINARY), '/trash',
             '--bind', str(self.home), HOME, '--bind', str(self.android), HOME + '/AndroidData', '--proc', '/proc', '--dev', '/dev',
             '--', str(SYSROOT / 'lib64/ld-linux-x86-64.so.2'), '--library-path', LIBRARIES, '/trash', home, action],
            input=payload, capture_output=True, timeout=60)
        lines = [line.split('\t') for line in result.stdout.decode().splitlines()]
        return result.returncode, [[kind, urllib.parse.unquote(a), urllib.parse.unquote(b)] for kind, a, b in lines]

    def test_trash_and_restore_in_the_home(self):
        photo = self.home / 'Pictures/a b.jpg'
        photo.write_bytes(b'picture')
        code, lines = self.run_helper('trash', [HOME + '/Pictures/a b.jpg'])
        self.assertEqual((code, lines), (0, [['OK', 'a b.jpg', HOME + '/Pictures/a b.jpg']]))
        self.assertFalse(photo.exists())
        trashed = self.home / '.local/share/Trash/files/a b.jpg'
        self.assertEqual(trashed.read_bytes(), b'picture')
        info = (self.home / '.local/share/Trash/info/a b.jpg.trashinfo').read_text()
        self.assertTrue(info.startswith('[Trash Info]\nPath=/Data/Users/tester/Pictures/a%20b.jpg\nDeletionDate='), info)
        photo.write_bytes(b'second')
        code, lines = self.run_helper('trash', [HOME + '/Pictures/a b.jpg'])
        self.assertEqual(lines[0][:2], ['OK', 'a b (2).jpg'])
        code, lines = self.run_helper('restore', ['a b.jpg', HOME + '/Pictures/a b.jpg'])
        self.assertEqual(lines[0][0], 'OK')
        self.assertEqual(photo.read_bytes(), b'picture')
        self.assertFalse(trashed.exists())
        code, lines = self.run_helper('restore', ['a b (2).jpg', HOME + '/Pictures/a b.jpg'])
        self.assertEqual(lines[0][0], 'ERR')
        self.assertEqual(photo.read_bytes(), b'picture')

    def test_android_storage_crosses_a_mount(self):
        photo = self.android / 'DCIM/shot.png'
        photo.write_bytes(b'x' * 300000)
        os.utime(photo, (1000000000, 1000000000))
        code, lines = self.run_helper('trash', [HOME + '/AndroidData/DCIM/shot.png'])
        self.assertEqual(lines[0][:2], ['OK', 'shot.png'])
        self.assertFalse(photo.exists())
        trashed = self.home / '.local/share/Trash/files/shot.png'
        self.assertEqual(trashed.stat().st_size, 300000)
        self.assertEqual(int(trashed.stat().st_mtime), 1000000000)
        code, lines = self.run_helper('restore', ['shot.png', HOME + '/AndroidData/DCIM/shot.png'])
        self.assertEqual(lines[0][0], 'OK')
        self.assertEqual(photo.stat().st_size, 300000)

    def test_refuses_everything_else(self):
        (self.home / 'Pictures/notes.txt').write_text('keep')
        (self.home / '.private').mkdir()
        (self.home / '.private/s.jpg').write_bytes(b'keep')
        (self.home / 'Pictures/link.jpg').symlink_to(HOME + '/.private/s.jpg')
        (self.home / 'Pictures/dirlink').symlink_to(HOME + '/.private')
        (self.home / 'Pictures/folder.jpg').mkdir()
        outside = Path(self.temporary.name) / 'outside.jpg'
        outside.write_bytes(b'keep')
        requests = [HOME + '/Pictures/notes.txt', HOME + '/.private/s.jpg', HOME + '/Pictures/link.jpg',
                    HOME + '/Pictures/dirlink/s.jpg', HOME + '/Pictures/folder.jpg', HOME + '/Pictures/../.private/s.jpg',
                    '/etc/x.jpg', HOME + '/missing.jpg']
        code, lines = self.run_helper('trash', requests)
        self.assertEqual(code, 0)
        self.assertEqual([line[0] for line in lines], ['ERR'] * len(requests))
        self.assertEqual((self.home / '.private/s.jpg').read_bytes(), b'keep')
        self.assertEqual((self.home / 'Pictures/notes.txt').read_text(), 'keep')
        for home in ('/Data/Users/.x', '/Data/Users/tester/Pictures', '/'):
            code, _ = self.run_helper('trash', [HOME + '/Pictures/a.jpg'], home=home)
            self.assertEqual(code, 2)


if __name__ == '__main__':
    unittest.main()
