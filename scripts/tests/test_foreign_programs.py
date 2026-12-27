from pathlib import Path
import importlib.util
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('assemble_rootfs', ROOT / 'scripts/assemble-openwave-rootfs.py')
rootfs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rootfs)


def header(machine):
    return b'\x7fELF\x02\x01\x01' + bytes(9) + b'\x03\x00' + machine.to_bytes(2, 'little') + bytes(44)


class ForeignProgramTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.addCleanup(setattr, rootfs, 'TRIPLE', rootfs.TRIPLE)

    def write(self, name, contents):
        path = self.folder / name
        path.write_bytes(contents)
        return path

    def test_only_programs_for_another_processor_are_foreign(self):
        intel, arm = self.write('intel', header(62)), self.write('arm', header(183))
        text = self.write('script', b'#!/bin/sh\n')
        link = self.folder / 'link'
        link.symlink_to('intel')
        for triple, foreign in (('aarch64-unknown-openwave', intel), ('x86_64-unknown-openwave', arm)):
            with self.subTest(triple=triple):
                rootfs.TRIPLE = triple
                self.assertEqual([path for path in (intel, arm, text, link) if rootfs.foreign_program(path)], [foreign])

    def test_a_foreign_program_is_still_refused_in_the_result(self):
        rootfs.TRIPLE = 'aarch64-unknown-openwave'
        with self.assertRaisesRegex(RuntimeError, 'Wrong ELF architecture'):
            rootfs.needed(self.write('intel', header(62)))

    def test_staged_programs_follow_a_linked_directory_without_replacing_the_base(self):
        link = self.folder / 'bin'
        link.symlink_to('usr/bin')
        staged, base = Path('/stage/bin/busybox'), Path('/base/usr/bin/env')
        resources = {Path('bin'): link, Path('usr/bin/env'): base,
                     Path('bin/busybox'): staged, Path('bin/env'): Path('/stage/bin/env')}
        result = rootfs.follow_directory_links(resources, [Path('bin')])
        self.assertEqual(result[Path('usr/bin/busybox')], staged)
        self.assertEqual(result[Path('usr/bin/env')], base)


if __name__ == '__main__':
    unittest.main()
