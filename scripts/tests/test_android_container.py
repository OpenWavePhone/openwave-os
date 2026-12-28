"""The image has a folder for everything the shell mounts from the Android container."""
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
SPEC = spec_from_file_location('assemble_openwave_rootfs', ROOT / 'scripts/assemble-openwave-rootfs.py')
ASSEMBLER = module_from_spec(SPEC)
sys.modules[SPEC.name] = ASSEMBLER
SPEC.loader.exec_module(ASSEMBLER)


class AndroidContainerFolders(unittest.TestCase):
    def test_only_images_with_the_settings_get_the_folders(self):
        with tempfile.TemporaryDirectory() as directory:
            tree = Path(directory)
            self.assertEqual(ASSEMBLER.container_mount_points(tree), [])
            settings = tree / ASSEMBLER.CONTAINER_SETTINGS
            settings.parent.mkdir(parents=True)
            settings.write_text((ROOT / 'config/display/android-container.conf').read_text())
            self.assertEqual(sorted(ASSEMBLER.container_mount_points(tree)),
                             ['apex', 'linkerconfig', 'odm', 'product', 'system', 'system_ext', 'vendor'])


if __name__ == '__main__':
    unittest.main()
