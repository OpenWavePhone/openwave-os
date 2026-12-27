"""The android-display extension: what the shell gains, and what it and applications still may not do."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[4]
TRIPLE = os.environ.get('OPENWAVE_TARGET_TRIPLE', 'x86_64-unknown-openwave')
BUILD = Path(os.environ.get('OPENWAVE_POLICY_BUILD', ROOT / 'out/boot-build' / TRIPLE / 'policy'))
SOURCE = ROOT / 'userspace/security/selinux'
MODULE = SOURCE / 'android-display/android-display.cil'
VERSION = (SOURCE / 'policy-version').read_text().strip()


class AndroidDisplayPolicy(unittest.TestCase):
    def compile(self, rule='', module=True):
        with tempfile.TemporaryDirectory() as directory:
            extra = Path(directory, 'rule.cil')
            extra.write_text((MODULE.read_text() if module else '') + rule + '\n')
            return subprocess.run(
                [BUILD / 'compile-policy', Path(directory, 'policy'), VERSION, BUILD / 'kernel.cil',
                 BUILD / 'services.cil', SOURCE / 'openwave.cil', ROOT / 'userspace/half/policies/half.cil', extra],
                capture_output=True, text=True)

    def assert_refused(self, rule):
        with self.subTest(rule=rule):
            result = self.compile(rule)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('neverallow', result.stderr)

    def test_compiles(self):
        result = self.compile()
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_shell_reaches_the_composer_only_with_the_module(self):
        for rule in ('(neverallow openwave_shell_t openwave_half_guest_t (binder (call)))',
                     '(neverallow openwave_half_guest_t openwave_shell_t (binder (call)))',
                     '(neverallow openwave_shell_t openwave_half_binder_t (chr_file (open)))',
                     '(neverallow openwave_shell_t openwave_half_vendor_t (file (execute)))'):
            self.assert_refused(rule)
            result = self.compile(rule, module=False)
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_allocator_opens_the_heap_only_with_the_module(self):
        for rule in ('(neverallow openwave_half_guest_t openwave_dma_heap_t (chr_file (open)))',
                     '(neverallow openwave_half_guest_t openwave_dma_heap_t (chr_file (ioctl)))',
                     '(neverallow openwave_half_guest_t openwave_gpu_t (chr_file (open)))'):
            self.assert_refused(rule)
            result = self.compile(rule, module=False)
            self.assertEqual(result.returncode, 0, result.stderr)
        result = self.compile('(allow openwave_half_guest_t openwave_dma_heap_t (chr_file (open)))', module=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('neverallow', result.stderr)

    def test_heap_stays_closed_to_everything_else(self):
        for domain in ('openwave_app_t', 'openwave_shell_t', 'openwave_appd_t', 'openwave_android_t',
                       'openwave_system_t', 'openwave_half_backend_t', 'openwave_half_android_t'):
            self.assert_refused(f'(allow {domain} openwave_dma_heap_t (chr_file (open)))')
        self.assert_refused('(allow openwave_half_guest_t openwave_dma_heap_t (chr_file (write)))')
        self.assert_refused('(allowx openwave_half_guest_t openwave_dma_heap_t (ioctl chr_file (0x4801)))')
        self.assert_refused('(typeattributeset openwave_dma_heap_allocator (openwave_app_t))'
                            '(allow openwave_app_t openwave_dma_heap_t (chr_file (open)))')

    def test_applications_and_the_shell_stay_confined(self):
        for rule in ('(allow openwave_app_t openwave_android_gpu_t (chr_file (open)))',
                     '(allow openwave_app_t openwave_half_binder_t (chr_file (open)))',
                     '(allow openwave_app_t openwave_half_guest_t (binder (call)))',
                     '(allow openwave_app_t openwave_half_vendor_t (file (execute)))',
                     '(allow openwave_shell_t self (binder (set_context_mgr)))',
                     '(allow openwave_shell_t openwave_half_vendor_t (file (write)))',
                     '(allow openwave_shell_t openwave_half_vendor_t (file (execute_no_trans)))',
                     '(allow openwave_shell_t openwave_half_guest_t (process (ptrace)))',
                     '(allow openwave_shell_t openwave_binder_control_t (chr_file (open)))',
                     '(allowx openwave_shell_t openwave_half_binder_t (ioctl chr_file (0x6207)))'):
            self.assert_refused(rule)


if __name__ == '__main__':
    unittest.main()
