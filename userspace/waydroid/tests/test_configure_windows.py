"""The per-application window adapter sets exactly one property, idempotently."""
from pathlib import Path
import configparser
import importlib.util
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[1] / 'configure_windows.py'
spec = importlib.util.spec_from_file_location('configure_windows', SOURCE)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

CFG = '[waydroid]\narch = x86_64\nbinder = binder\n\n[properties]\nro.sf.lcd_density = 180\n'


class ConfigureWindowsTests(unittest.TestCase):
    def test_cfg_gains_only_the_property_and_keeps_everything_else(self):
        updated = module.configure_cfg(CFG)
        config = configparser.ConfigParser(); config.read_string(updated)
        self.assertEqual(config['properties']['persist.waydroid.multi_windows'], 'false')
        self.assertEqual(config['properties']['persist.waydroid.width'], '')
        self.assertEqual(config['properties']['persist.waydroid.height'], '')
        self.assertNotIn('persist.waydroid.task_streams', config['properties'])
        self.assertEqual(config['properties']['ro.setupwizard.mode'], 'DISABLED')
        self.assertEqual(config['properties']['ro.sf.lcd_density'], '320')
        # Waydroid's 180 is replaced: 180 makes the QEMU display a tablet.
        self.assertEqual(config['waydroid']['binder'], 'binder')
        self.assertIsNone(module.configure_cfg(updated))

    def test_cfg_without_properties_section(self):
        updated = module.configure_cfg('[waydroid]\narch = x86_64\n')
        self.assertIn('persist.waydroid.multi_windows = false', updated)

    def test_legacy_image_path_moves_to_the_android_package(self):
        text = '[waydroid]\nimages_path = /usr/share/waydroid-extra/images\nsystem_ota = x\n'
        updated = module.configure_cfg(text)
        self.assertIn('images_path = /Applications/org.openwave.androidsupport/images', updated)
        self.assertIn('system_ota = x', updated)
        self.assertIsNone(module.configure_cfg(updated))

    def test_other_image_paths_are_kept(self):
        updated = module.configure_cfg('[waydroid]\nimages_path = /var/lib/waydroid/images\n')
        self.assertIn('images_path = /var/lib/waydroid/images', updated)

    def test_uninitialized_cfg_is_refused(self):
        with self.assertRaises(ValueError):
            module.configure_cfg('[other]\nx = 1\n')

    def test_prop_line_is_unique_and_overrides_false(self):
        text = 'ro.hardware.gralloc=gbm\npersist.waydroid.multi_windows=true\npersist.waydroid.width=720\nwaydroid.x=1\n'
        updated = module.configure_prop(text)
        self.assertEqual(updated.count('persist.waydroid.multi_windows='), 1)
        self.assertNotIn('width=720', updated)
        self.assertIn('persist.waydroid.multi_windows=false\n', updated)
        self.assertIn('persist.waydroid.width=\n', updated)
        self.assertNotIn('task_streams', updated)
        self.assertIn('ro.hardware.gralloc=gbm\n', updated)
        self.assertIsNone(module.configure_prop(updated))

    def test_window_fills_the_phone_below_the_status_bar(self):
        small = dict(module.window_properties((544, 960), 1.4))
        self.assertEqual((small['persist.waydroid.width'], small['persist.waydroid.height']), ('389', '651'))
        # 1080x2400 at twice the shell's scale: the same width for Android's apps as without phoc, 384 dp.
        large = dict(module.window_properties((1080, 2400), 2.8125))
        self.assertEqual((large['persist.waydroid.width'], large['persist.waydroid.height']), ('384', '819'))
        self.assertEqual(large['ro.sf.lcd_density'], '450')
        self.assertEqual(large['persist.waydroid.multi_windows'], 'false')

    def test_scale_is_the_one_phoc_works_out(self):
        settings = configparser.ConfigParser()
        settings.read(SOURCE.parents[2] / 'OceanLauncher/OceanLauncher/phoc/phoc.ini')
        fit = [int(length) for length in settings['output:*%*%*']['fit'].split('x')]
        self.assertEqual(fit, [module.SHELL_WIDTH // 2, module.SHELL_HEIGHT // 2])
        for screen, scale in (((544, 960), 1.4), ((720, 1600), 1.9), ((1080, 2400), 2.8), ((1440, 3120), 3.75)):
            self.assertEqual(module.phoc_scale(screen), scale)

    def test_size_is_only_fixed_with_phoc(self):
        screen = lambda: (544, 960)
        self.assertEqual(module.wanted_properties({}, screen), module.PROPERTIES)
        self.assertEqual(module.wanted_properties({module.BACKEND: 'auto'}, screen), module.PROPERTIES)
        self.assertEqual(module.wanted_properties({module.BACKEND: 'phoc'}, lambda: None), module.PROPERTIES)
        fixed = module.wanted_properties({module.BACKEND: 'phoc'}, screen)
        self.assertIn('persist.waydroid.width=389\n', module.configure_prop('', fixed))
        # Back to the shell on its own.
        self.assertIn('persist.waydroid.width=\n', module.configure_prop(module.configure_prop('', fixed)))
        self.assertEqual(module.configure_cfg(module.configure_cfg(CFG, fixed)), module.configure_cfg(CFG))

    def test_screen_size_comes_from_the_connected_screen(self):
        with tempfile.TemporaryDirectory() as folder:
            for name, status, modes in (('card0-DP-1', 'disconnected', ''), ('card0-DSI-1', 'connected', '1080x2400\n720x1600\n'),
                                        ('card0-HDMI-A-1', 'connected', '1920x1080\n'), ('card0-Writeback-1', 'unknown', '')):
                output = Path(folder, name)
                output.mkdir()
                (output / 'status').write_text(status + '\n')
                (output / 'modes').write_text(modes)
            Path(folder, 'card0').mkdir()
            self.assertEqual(module.screen_size(Path(folder)), (1080, 2400))
        self.assertIsNone(module.screen_size(Path(folder)))

    def test_source_touches_only_fixed_files(self):
        text = SOURCE.read_text()
        self.assertIn("ROOT = Path('/var/lib/waydroid')", text)
        self.assertIn("('waydroid.cfg', configure_cfg), ('waydroid_base.prop', configure_prop)", text)
        self.assertNotIn('subprocess', text)
        self.assertTrue(text.startswith('#!/usr/bin/python3.14 -I\n'))


if __name__ == '__main__':
    unittest.main()
