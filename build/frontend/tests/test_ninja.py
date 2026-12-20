import os
import signal
import stat
import subprocess
import sys
import time
import unittest

from . import fixture, wire
from .test_frontend import AVAILABLE, NINJA, FrontendCase, sleepers, sleepers_after


def wait_for_sleeper(seconds=60):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if sleepers():
            return True
        time.sleep(0.1)
    return False


class AospNinjaTests(FrontendCase):
    def test_the_binary_is_the_pinned_one(self):
        version = subprocess.run([NINJA, '--version'], capture_output=True, text=True).stdout.strip()
        self.assertEqual(version, '1.9.0.git')
        usage = subprocess.run([NINJA, '--help'], capture_output=True, text=True)
        self.assertIn('--frontend_file', usage.stdout + usage.stderr)

    def test_clean_build_then_no_op_build(self):
        first = self.build()
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertIn('[100% 3/3] Build completed successfully', first.stdout)
        second = self.build()
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertIn('no work to do', second.stdout)
        self.assertIn('Build completed successfully', second.stdout)

    def test_the_gn_regeneration_edge_is_labelled(self):
        self.assertEqual(self.build().returncode, 0)
        (self.root / 'out' / 'b' / 'build.ninja.stamp').unlink()
        result = self.build()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('GN: Regenerating ninja files', result.stdout)

    def test_a_log_from_a_newer_ninja_is_not_rebuilt_without_consent(self):
        self.build()
        log = self.root / 'out' / 'b' / '.ninja_log'
        newer = log.read_text().replace('# ninja log v5', '# ninja log v7', 1)
        log.write_text(newer)
        refused = self.build()
        self.assertEqual(refused.returncode, 1)
        self.assertIn('--accept-full-rebuild', refused.stderr)
        self.assertEqual(log.read_text(), newer)
        dry = self.build('--accept-full-rebuild', '-n')
        self.assertEqual(dry.returncode, 0, dry.stdout + dry.stderr)
        self.assertEqual(log.read_text(), newer)
        accepted = self.build('--accept-full-rebuild')
        self.assertEqual(accepted.returncode, 0, accepted.stdout + accepted.stderr)
        self.assertIn('host Executable: appexe', accepted.stdout)
        self.assertEqual((log.parent / '.ninja_log.v7').read_text(), newer)
        self.assertTrue(log.read_text().startswith('# ninja log v5'))

    def test_independent_build_directories_build_at_the_same_time(self):
        fixture.add_slow_module(self.root, 3)
        self.assertEqual(self.build().returncode, 0)
        other = [part if part != 'out/b' else 'out/c' for part in self.command()]
        for stamp in (self.root / 'out' / 'b').rglob('sleeper.stamp'):
            stamp.unlink()
        processes = [subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=self.env)
                     for command in (self.command(), other)]
        outputs = [process.communicate(timeout=120)[0] for process in processes]
        for process, output in zip(processes, outputs):
            self.assertEqual(process.returncode, 0, output)
            self.assertIn('Build completed successfully', output)
        self.assertEqual(list((self.root / 'out').glob('.ninja_fifo.*')), [])

    def test_a_second_build_of_the_same_directory_is_refused(self):
        fixture.add_slow_module(self.root, 8)
        first = subprocess.Popen(self.command(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=self.env)
        try:
            self.assertTrue(wait_for_sleeper())
            second = self.build()
            self.assertEqual(second.returncode, 1)
            self.assertIn('already building', second.stderr)
        finally:
            output = first.communicate(timeout=120)[0]
        self.assertEqual(first.returncode, 0, output)

    def test_hangup_stops_the_children(self):
        fixture.add_slow_module(self.root, 55)
        process = subprocess.Popen(self.command('-j2'), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=self.env)
        self.assertTrue(wait_for_sleeper())
        started = time.monotonic()
        process.send_signal(signal.SIGHUP)
        process.communicate(timeout=60)
        self.assertEqual(process.returncode, 128 + signal.SIGHUP)
        self.assertLess(time.monotonic() - started, 10)
        self.assertEqual(sleepers_after(5), '')

    def test_a_killed_frontend_leaves_no_ninja_or_children(self):
        fixture.add_slow_module(self.root, 55)
        process = subprocess.Popen(self.command('-j2'), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=self.env)
        self.assertTrue(wait_for_sleeper())
        process.kill()
        process.wait()
        self.assertEqual(sleepers_after(10), '')
        result = self.build('--scan-only')
        self.assertEqual(result.returncode, 0)

    def test_ci_output_has_no_escape_sequences(self):
        (self.root / 'app' / 'main.c').write_text('#warning look here\n#include "util.h"\nint main(void) { return util(); }\n')
        gni = self.root / 'gnlib' / 'clang_toolchain.gni'
        gni.write_text(gni.read_text().replace('{{cflags_c}} -c', '{{cflags_c}} -fdiagnostics-color=always -c'))
        env = dict(self.env, CI='1')
        command = [part for part in self.command() if part != '--no-interactive']
        result = subprocess.run(command, capture_output=True, text=True, env=env, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('look here', result.stdout)
        self.assertNotIn('\x1b', result.stdout)


@unittest.skipUnless(AVAILABLE, 'needs gn and the AOSP ninja')
class BrokenStreamTests(FrontendCase):
    def fake_ninja(self, payload, status):
        path = self.root.parent / 'fake-ninja'
        path.write_text('#!/usr/bin/env python3\nimport sys\n'
                        'if "--help" in sys.argv: print("--frontend_file FILE"); sys.exit(0)\n'
                        'if "--version" in sys.argv: print("fake"); sys.exit(0)\n'
                        'stream = open(sys.argv[sys.argv.index("--frontend_file") + 1], "wb")\n'
                        'stream.write(%r)\nstream.close()\nsys.exit(%d)\n' % (payload, status))
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return dict(self.env, OPENWAVE_NINJA=str(path))

    def run_with(self, payload, status):
        return subprocess.run(self.command(), capture_output=True, text=True,
                              env=self.fake_ninja(payload, status), timeout=60)

    def test_a_truncated_frame_is_reported_and_the_exit_status_kept(self):
        result = self.run_with(wire.frame(wire.build_started()) + wire.varint(500) + b'short', 7)
        self.assertEqual(result.returncode, 7, result.stdout + result.stderr)
        self.assertIn('stream ended inside a frame', result.stderr)

    def test_an_undecodable_message_is_skipped(self):
        payload = wire.frame(b'\x07\xff\xff') + wire.frame(wire.build_started()) + wire.frame(wire.build_finished())
        result = self.run_with(payload, 0)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('malformed frontend message skipped', result.stderr)

    def test_a_stream_that_stops_early_is_reported(self):
        result = self.run_with(wire.frame(wire.build_started()), 0)
        self.assertIn('ended before Ninja reported the end of the build', result.stderr)


if __name__ == '__main__':
    unittest.main()
