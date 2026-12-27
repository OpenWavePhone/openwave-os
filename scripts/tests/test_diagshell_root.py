from pathlib import Path
import importlib.util
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / f'scripts/{name}.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


stage, validator = load('stage-systemd-rootfs'), load('validate-systemd-rootfs')
SHELL = Path('usr/share/openwave/diagshell')


class DiagnosticShellRootTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.daemons, self.root = Path(folder.name) / 'daemons', Path(folder.name) / 'root'
        unit = self.daemons / 'usr/lib/systemd/system/diagshell@.service'
        for directory in (self.daemons / 'System/Services', unit.parent, self.daemons / SHELL / 'bin',
                          self.daemons / SHELL / 'proc', self.root):
            directory.mkdir(parents=True)
        unit.write_text((ROOT / 'userspace/daemons/logger/diagshell@.service').read_text())
        self.program = self.daemons / SHELL / 'bin/diagshell'
        self.program.write_text('program')
        (self.daemons / SHELL / 'bin/sh').symlink_to('busybox')

    def problems(self):
        stage.overlay_daemons(self.daemons, self.root, [0])
        return [problem for problem in validator.validate(self.root) if 'diagshell' in problem]

    def test_the_shell_root_is_staged_with_its_mount_points(self):
        self.assertEqual(self.problems(), [])
        self.assertTrue((self.root / SHELL / 'proc').is_dir())
        self.assertTrue((self.root / SHELL / 'bin/sh').is_symlink())

    def test_a_program_missing_from_the_service_root_is_reported(self):
        self.program.unlink()
        self.assertEqual(self.problems(), ['diagshell@.service: missing executable /bin/diagshell'])


if __name__ == '__main__':
    unittest.main()
