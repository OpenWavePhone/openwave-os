import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from build.frontend.tests import fixture

ROOT = Path(__file__).resolve().parents[2]
GN, _ = fixture.tools()
NINJA = shutil.which('ninja')


def generate(directory, *arguments):
    args = ' '.join(['openwave_sysroot_mode="build"', *arguments])
    result = subprocess.run([GN, f'--root={ROOT}', 'gen', str(directory), f'--args={args}'],
                            capture_output=True, text=True)
    if result.returncode:
        raise AssertionError(result.stderr)
    commands = subprocess.run([NINJA, '-C', str(directory), '-t', 'commands', 'all'], capture_output=True, text=True)
    return commands.stdout


@unittest.skipUnless(GN and NINJA, 'needs gn and ninja')
class OutputIsolationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=ROOT / 'out' if (ROOT / 'out').is_dir() else None)
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)

    def test_two_configurations_never_share_host_or_sysroot_directories(self):
        first = generate(self.base / 'first')
        second = generate(self.base / 'second')
        for name, text, other in (('first', first, 'second'), ('second', second, 'first')):
            own = str(self.base / name)
            self.assertIn(f'{own}/openwave-sysroot/x86_64-unknown-openwave', text)
            self.assertIn(f'{own}/openwave-sysroot-bootstrap/x86_64-unknown-openwave', text)
            self.assertIn(f'{own}/openwave-host/linux-x86_64', text)
            self.assertNotIn(str(self.base / other), text)
            self.assertIsNone(re.search(r'/out/openwave-(host|sysroot)', text))

    def test_the_target_architecture_selects_its_own_sysroot_directory(self):
        arm = generate(self.base / 'arm', 'target_cpu="arm64"')
        self.assertIn(f'{self.base / "arm"}/openwave-sysroot/aarch64-unknown-openwave', arm)
        self.assertNotIn('x86_64-unknown-openwave/usr', arm.replace(str(self.base / 'arm'), ''))

    def test_an_explicit_sysroot_override_is_honoured_and_not_relocated(self):
        text = generate(self.base / 'fixed', 'openwave_sysroot="//out/elsewhere"')
        self.assertIn(f'--sysroot={ROOT}/out/elsewhere', text)
        self.assertNotIn(f'{self.base / "fixed"}/openwave-sysroot/', text)


if __name__ == '__main__':
    unittest.main()
