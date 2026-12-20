import os
import pty
import re
import select
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

from build.frontend.tests import fixture

LAUNCHER = fixture.REPO / 'build-openwave'
GN, NINJA = fixture.tools()
AVAILABLE = bool(GN and NINJA)


def sleepers():
    return subprocess.run(['pgrep', '-f', r'slow/sleep\.py [0-9]'], capture_output=True, text=True).stdout.strip()


def sleepers_after(seconds):
    deadline = time.monotonic() + seconds
    found = sleepers()
    while found and time.monotonic() < deadline:
        time.sleep(0.2)
        found = sleepers()
    return found


@unittest.skipUnless(AVAILABLE, 'needs gn and the AOSP ninja (build/frontend/ninja_build.py)')
class FrontendCase(unittest.TestCase):
    git = True

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name) / 'tree'
        fixture.make_project(self.root, git=self.git)
        self.env = dict(os.environ, OPENWAVE_GN=GN, OPENWAVE_NINJA=NINJA, TERM='xterm')
        self.env.pop('CI', None)

    def command(self, *args):
        return [sys.executable, str(LAUNCHER), '--root', str(self.root), '-C', 'out/b', '--no-interactive', *args]

    def build(self, *args):
        return subprocess.run(self.command(*args), capture_output=True, text=True, env=self.env, timeout=300)

    def log(self, name='build.log'):
        return (self.root / 'out' / name).read_text()


class CleanAndIncrementalTests(FrontendCase):
    def test_clean_build_then_no_change_then_source_header_and_build_file_edits(self):
        first = self.build('-j2')
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        order = [first.stdout.index(text) for text in (
            'Scanning source directories...', 'Checking repository state...',
            'Checking build configuration...', 'Generating Ninja build files...')]
        self.assertEqual(order, sorted(order))
        self.assertRegex(first.stdout, r'\[ 33% 1/3\] host C: appexe')
        self.assertRegex(first.stdout, r'\[100% 3/3\] host Executable: appexe')
        self.assertRegex(first.stdout, r'\[100% 3/3\] Build completed successfully \(\d\d:\d\d \(mm:ss\)\)')

        second = self.build()
        self.assertEqual(second.returncode, 0, second.stdout)
        self.assertIn('Build graph unchanged.', second.stdout)
        self.assertNotIn('Generating Ninja build files', second.stdout)
        self.assertIn('ninja: no work to do.', second.stdout)

        (self.root / 'app' / 'main.c').write_text('#include "util.h"\nint main(void) { return util() + 0; }\n')
        third = self.build()
        self.assertEqual(third.returncode, 0, third.stdout)
        self.assertNotIn('Generating Ninja build files', third.stdout)
        self.assertIn('Build graph unchanged.', third.stdout)
        self.assertRegex(third.stdout, r'\[ 50% 1/2\] host C: appexe')
        self.assertRegex(third.stdout, r'\[100% 2/2\] host Executable: appexe')

        (self.root / 'app' / 'util.h').write_text('int util(void);\nint unused_extra(void);\n')
        fourth = self.build()
        self.assertEqual(fourth.returncode, 0, fourth.stdout)
        self.assertRegex(fourth.stdout, r'\[100% 3/3\] host Executable: appexe')
        self.assertNotIn('Generating Ninja build files', fourth.stdout)

        build_file = self.root / 'app' / 'BUILD.gn'
        build_file.write_text(build_file.read_text() + '\ngroup("extra_group") {\n}\n')
        fifth = self.build()
        self.assertEqual(fifth.returncode, 0, fifth.stdout)
        self.assertIn('Generating Ninja build files...', fifth.stdout)
        self.assertIn('ninja: no work to do.', fifth.stdout)

    def test_gni_change_regenerates(self):
        self.build()
        gni = self.root / 'templates' / 'module.gni'
        gni.write_text(gni.read_text() + '\n')
        result = self.build()
        self.assertIn('Generating Ninja build files...', result.stdout)

    def test_new_module_updates_the_registry_and_regenerates(self):
        self.build()
        fixture.write(self.root / 'system' / 'services' / 'example' / 'BUILD.gn',
                      'openwave_module("example") {\n  deps = [ ":stamp" ]\n}\n\ngroup("stamp") {\n}\n')
        result = self.build()
        self.assertEqual(result.returncode, 0, result.stdout)
        lines = result.stdout.splitlines()
        self.assertIn('Discovered new module: system/services/example', lines)
        self.assertLess(lines.index('Discovered new module: system/services/example'),
                        lines.index('Updating module registry...'))
        self.assertLess(lines.index('Updating module registry...'), lines.index('Generating Ninja build files...'))
        self.assertIn('//system/services/example:example',
                      (self.root / 'out' / 'discovery' / 'module_registry.gni').read_text())
        graph = subprocess.run([GN, 'desc', '--root=%s' % self.root, str(self.root / 'out' / 'b'), '//modules:modules', 'deps'],
                               capture_output=True, text=True)
        self.assertIn('//system/services/example:example', graph.stdout)

    def test_removed_and_renamed_modules(self):
        fixture.write(self.root / 'old' / 'BUILD.gn', 'openwave_module("thing") {\n}\n')
        self.build()
        (self.root / 'new').mkdir()
        os.rename(self.root / 'old' / 'BUILD.gn', self.root / 'new' / 'BUILD.gn')
        (self.root / 'old').rmdir()
        moved = self.build()
        self.assertIn('Module relocated: //old:thing -> //new:thing', moved.stdout)
        self.assertIn('Generating Ninja build files...', moved.stdout)
        os.remove(self.root / 'new' / 'BUILD.gn')
        removed = self.build()
        self.assertIn('Module removed: //new:thing', removed.stdout)
        self.assertEqual(removed.returncode, 0, removed.stdout)

    def test_uncommitted_and_untracked_changes_build_immediately(self):
        self.build()
        (self.root / 'app' / 'main.c').write_text('int main(void) { return 0; }\n')
        status = subprocess.run(['git', 'status', '--porcelain'], cwd=self.root, capture_output=True, text=True).stdout
        self.assertIn('app/main.c', status)
        result = self.build()
        self.assertIn('host C: appexe', result.stdout)
        fixture.write(self.root / 'app' / 'untracked.c', 'int untracked(void) { return 3; }\n')
        warned = self.build()
        self.assertIn('not declared', warned.stderr)
        self.assertEqual(warned.returncode, 0)

    def test_parallel_build_runs_and_reports_all_actions(self):
        for index in range(6):
            fixture.write(self.root / 'app' / ('extra%d.c' % index), 'int extra%d(void) { return %d; }\n' % (index, index))
        build_file = self.root / 'app' / 'BUILD.gn'
        names = ', '.join('"extra%d.c"' % i for i in range(6))
        build_file.write_text(build_file.read_text().replace('"util.c" ]', '"util.c", %s ]' % names))
        result = self.build('-j6')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r'\[100% 9/9\] host Executable: appexe')
        metrics = __import__('json').loads(self.log('build_metrics.json'))
        self.assertEqual(metrics['actions_finished'], 9)


class PlainDirectoryTests(FrontendCase):
    git = False

    def test_build_without_git(self):
        result = self.build()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Checking repository state...', result.stdout)
        (self.root / 'app' / 'main.c').write_text('int main(void) { return 0; }\n')
        again = self.build()
        self.assertIn('host C: appexe', again.stdout)
        self.assertNotIn('Generating Ninja build files', again.stdout)


class FailureTests(FrontendCase):
    def test_compile_error_is_reported_with_exit_status_and_logs(self):
        fixture.add_failing_module(self.root)
        result = self.build('-j2')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('FAILED: host C: brokenexe', result.stdout)
        self.assertIn('bad.c', result.stdout)
        self.assertRegex(result.stdout, r'#### failed to build some targets \(\d\d:\d\d \(mm:ss\)\) ####')
        self.assertIn('FAILED: host C: brokenexe', self.log('error.log'))
        import gzip
        verbose = gzip.open(self.root / 'out' / 'verbose.log.gz', 'rt').read()
        self.assertIn('command:', verbose)

    def test_invalid_build_gn_fails_in_generation(self):
        self.build()
        build_file = self.root / 'app' / 'BUILD.gn'
        build_file.write_text(build_file.read_text() + '\ngroup("broken_group") {\n  deps = [ "//does/not:exist" ]\n}\n')
        build_file.write_text(build_file.read_text().replace('deps = [ ":appexe" ]', 'deps = [ ":appexe", ":broken_group" ]'))
        result = self.build()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('gn gen failed', result.stderr)
        self.assertIn('failed to build some targets', result.stdout)

    def test_duplicate_module_registration_stops_before_gn(self):
        fixture.write(self.root / 'dup' / 'BUILD.gn', 'openwave_module("d") {\n}\nopenwave_module("d") {\n}\n')
        result = self.build()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Duplicate module registration', result.stderr)
        self.assertNotIn('Generating Ninja build files', result.stdout)

    def test_missing_declared_source_is_reported_before_building(self):
        self.build()
        (self.root / 'app' / 'util.c').unlink()
        result = self.build()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('still lists it', result.stderr)


class CorruptionTests(FrontendCase):
    def test_every_corrupted_discovery_file_is_survived(self):
        self.build()
        discovery = self.root / 'out' / 'discovery'
        for name in ('scan_cache.json', 'source_inventory.json', 'repository_inventory.json', 'discovery_state.json'):
            (discovery / name).write_text('\x00garbage')
        (discovery / 'source_files.json.gz').write_bytes(b'nope')
        result = self.build()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('corrupted', result.stderr)
        self.assertIn('Generating Ninja build files...', result.stdout)
        again = self.build()
        self.assertIn('Build graph unchanged.', again.stdout)


class OutputTests(FrontendCase):
    def test_non_interactive_output_has_no_escape_sequences(self):
        result = self.build()
        self.assertNotIn('\x1b', result.stdout)
        self.assertNotIn('\r', result.stdout)

    def test_structured_logs_are_written(self):
        self.build()
        out = self.root / 'out'
        for name in ('build.log', 'error.log', 'verbose.log.gz', 'build.trace.gz', 'build_progress.pb', 'build_metrics.json'):
            self.assertTrue((out / name).exists(), name)
        import gzip, json
        metrics = json.loads((out / 'build_metrics.json').read_text())
        for key in ('scan_seconds', 'gn_seconds', 'ninja_seconds', 'total_seconds', 'exit_status', 'schema'):
            self.assertIn(key, metrics)
        trace = json.loads(gzip.open(out / 'build.trace.gz', 'rt').read())
        self.assertTrue(trace['traceEvents'])
        self.assertIn('Scanning source directories...', (out / 'build.log').read_text())

    def test_scan_only_does_not_touch_gn_or_ninja(self):
        result = self.build('--scan-only')
        self.assertEqual(result.returncode, 0)
        self.assertIn('1 modules registered.', result.stdout)
        self.assertFalse((self.root / 'out' / 'b').exists())

    def test_quiet_prints_no_progress_lines(self):
        result = self.build('--quiet')
        self.assertNotIn('host C: appexe', result.stdout)
        self.assertIn('Build completed successfully', result.stdout)

    def test_verbose_shows_commands(self):
        result = self.build('--verbose')
        self.assertRegex(result.stdout, r'\] .*cc .*main\.c')

    def test_a_missing_aosp_ninja_stops_with_the_command_that_builds_it(self):
        env = dict(self.env, OPENWAVE_NINJA='/nonexistent')
        result = subprocess.run(self.command(), capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 1)
        self.assertIn('ninja_build.py --fetch', result.stderr)
        self.assertFalse((self.root / 'out' / 'b' / '.ninja_log').exists())


class InteractiveTests(FrontendCase):
    def run_pty(self, *args, interrupt_after=None, marker=None):
        master, slave = pty.openpty()
        import fcntl, struct, termios
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 0, 0))
        command = [sys.executable, str(LAUNCHER), '--root', str(self.root), '-C', 'out/b', *args]
        process = subprocess.Popen(command, stdin=slave, stdout=slave, stderr=slave, env=self.env, close_fds=True)
        os.close(slave)
        captured = b''
        deadline = time.monotonic() + 120
        interrupted = False
        while time.monotonic() < deadline:
            ready, _, _ = select.select([master], [], [], 0.2)
            if ready:
                try:
                    chunk = os.read(master, 65536)
                except OSError:
                    break
                if not chunk:
                    break
                captured += chunk
            if interrupt_after and not interrupted and interrupt_after.encode() in captured:
                time.sleep(0.5)
                process.send_signal(signal.SIGINT)
                interrupted = True
            if process.poll() is not None and not ready:
                break
        process.wait(timeout=60)
        os.close(master)
        return process.returncode, captured.decode(errors='replace')

    def test_interactive_build_uses_scroll_region_and_restores_the_terminal(self):
        code, text = self.run_pty('-j2')
        self.assertEqual(code, 0, text)
        self.assertIn('\x1b[?25l', text)
        self.assertIn('\x1b[r', text)
        self.assertTrue(text.rstrip().split('####')[0].count('\x1b[?25h') >= 1 or '\x1b[?25h' in text)
        self.assertIn('Build completed successfully', text)
        self.assertRegex(re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', text), r'\[100% 3/3\] host Executable: appexe')

    def run_pty_screens(self, watch, rows=24, columns=80):
        import fcntl, struct, termios
        from build.frontend.tests.screen import Screen
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, columns, 0, 0))
        command = [sys.executable, str(LAUNCHER), '--root', str(self.root), '-C', 'out/b', '-j2']
        process = subprocess.Popen(command, stdin=slave, stdout=slave, stderr=slave, env=self.env, close_fds=True)
        os.close(slave)
        screen = Screen(columns, rows)
        snapshots = {}
        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            ready, _, _ = select.select([master], [], [], 0.2)
            if ready:
                try:
                    chunk = os.read(master, 65536)
                except OSError:
                    break
                if not chunk:
                    break
                screen.feed(chunk.decode(errors='replace'))
                for marker in watch:
                    if marker not in snapshots and marker in screen.text():
                        snapshots[marker] = screen.text()
            if process.poll() is not None and not ready:
                break
        process.wait(timeout=60)
        os.close(master)
        return process.returncode, screen, snapshots

    def test_a_console_job_prints_its_output_above_the_pinned_table(self):
        fixture.add_console_module(self.root)
        code, screen, snapshots = self.run_pty_screens(['line 6', 'Build completed'])
        self.assertEqual(code, 0, screen.text())
        middle = snapshots['line 6']
        self.assertIn('line 5', middle)
        rows = middle.split('\n')
        timer = [index for index, row in enumerate(rows) if re.match(r'\[ *\d+:\d\d \] target Console: loud job', row)]
        output_rows = [index for index, row in enumerate(rows) if 'line 5' in row]
        self.assertTrue(timer, middle)
        self.assertLess(output_rows[0], timer[0])
        final = snapshots['Build completed']
        for number in range(12):
            self.assertIn('line %d' % number, final)
        self.assertIn('Build completed successfully', final)

    def test_interrupt_stops_ninja_children_and_restores_the_terminal(self):
        fixture.add_slow_module(self.root, 55)
        code, text = self.run_pty('-j2', interrupt_after='target Sleep: sleeper')
        self.assertEqual(code, 130, text)
        self.assertIn('build interrupted', text)
        self.assertIn('\x1b[?25h', text)
        self.assertEqual(sleepers_after(5), '')


class SigtermTests(FrontendCase):
    def test_sigterm_terminates_ninja_and_exits_nonzero(self):
        fixture.add_slow_module(self.root, 55)
        process = subprocess.Popen(self.command('-j2'), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=self.env)
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline and not sleepers():
            time.sleep(0.2)
        process.send_signal(signal.SIGTERM)
        try:
            rest, _ = process.communicate(timeout=60)
        except subprocess.TimeoutExpired:
            process.kill()
            self.fail('frontend did not exit after SIGTERM')
        self.assertNotEqual(process.returncode, 0)
        self.assertEqual(sleepers_after(5), '')


if __name__ == '__main__':
    unittest.main()
