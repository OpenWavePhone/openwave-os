from pathlib import Path
import importlib.util
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('assemble_rootfs', ROOT / 'scripts/assemble-openwave-rootfs.py')
rootfs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rootfs)


class PrivateLibraryTests(unittest.TestCase):
    def test_directories(self):
        hybris = [Path('usr/lib64/hybris')]
        for path, expected in {
            'usr/lib64/hybris/libEGL.so.1.0.0': hybris,
            'usr/lib64/hybris/libhybris/linker/q.so': hybris,
            'usr/plugins/platforms/libhwcomposer.so': hybris,
            'usr/plugins/platforms/libqeglfs.so': [],
            'usr/lib64/libEGL.so.1.0.0': [],
            'usr/bin/gsettings': [],
            'usr/lib64/hybris-other/lib.so': [],
            **{'System/Applications/com.openwave.shell/' + name:
               [Path('System/Applications/com.openwave.shell', directory) for directory in ('lib', 'lib64')]
               for name in ('bin/ocean-launcher', 'bin/phoc', 'lib64/libinput.so.10')},
            'Applications/org.example/bin/a': [Path('Applications/org.example', name) for name in ('lib', 'lib64')],
        }.items():
            with self.subTest(path=path):
                self.assertEqual(rootfs.private_libraries(Path(path)), expected)

    def test_the_sysroot_copy_of_phocs_libraries_stays_out(self):
        self.assertFalse(rootfs.runtime_path(Path('usr/phoc/lib/libinput.so.10')))


if __name__ == '__main__':
    unittest.main()
