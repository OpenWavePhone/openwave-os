import argparse
import os
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

from . import buildconfig, logs, ninja_reader, scanner, status, terminal

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BUILD_DIR = 'out/openwave-x86_64'


def parse_args(argv):
    parser = argparse.ArgumentParser(prog='build-openwave', description='OpenWave build frontend')
    parser.add_argument('targets', nargs='*', help='ninja targets; default builds the GN default group')
    parser.add_argument('-C', '--build-dir', default=os.environ.get('OPENWAVE_BUILD_DIR', DEFAULT_BUILD_DIR))
    parser.add_argument('-j', dest='jobs', type=int, default=None)
    parser.add_argument('-k', dest='keep_going', type=int, default=None)
    parser.add_argument('-n', '--dry-run', action='store_true')
    parser.add_argument('--verbose', action='store_true')
    parser.add_argument('--quiet', action='store_true')
    parser.add_argument('--no-color', action='store_true')
    parser.add_argument('--no-interactive', action='store_true')
    parser.add_argument('--rescan', action='store_true')
    parser.add_argument('--force-gn', action='store_true')
    parser.add_argument('--scan-only', action='store_true')
    parser.add_argument('--gn')
    parser.add_argument('--ninja')
    parser.add_argument('--root', default=str(ROOT))
    parser.add_argument('--out-dir')
    return parser.parse_args(argv)


def elapsed_text(seconds):
    seconds = int(seconds)
    return '%02d:%02d' % (seconds // 60, seconds % 60)


class Frontend:
    def __init__(self, args, stdout=None, stderr=None):
        self.args = args
        self.stdout = stdout or sys.stdout
        self.stderr = stderr or sys.stderr
        self.root = Path(args.root).resolve()
        self.out_dir = Path(args.out_dir) if args.out_dir else self.root / 'out'
        build_dir = Path(args.build_dir)
        self.build_dir = build_dir if build_dir.is_absolute() else self.root / build_dir
        self.started = time.monotonic()
        self.metrics = {'scan_seconds': 0.0, 'gn_seconds': 0.0, 'ninja_seconds': 0.0}
        self.logset = None
        self.pending_notices = []
        self.sigterm = threading.Event()
        self.process = None

    def say(self, text):
        self.stdout.write(text + '\n')
        self.stdout.flush()
        if self.logset:
            self.logset.build_line(text)
        else:
            self.pending_notices.append(text)

    def warn(self, text):
        self.stderr.write(text + '\n')
        self.stderr.flush()
        if self.logset:
            self.logset.error_line(text)
            self.logset.build_line(text)
        else:
            self.pending_notices.append(text)

    def total_time(self):
        return time.monotonic() - self.started

    def finish_line(self, ok, interrupted=False):
        stamp = '(%s (mm:ss))' % elapsed_text(self.total_time())
        if interrupted:
            return '#### build interrupted %s ####' % stamp
        if ok:
            return '#### build completed successfully %s ####' % stamp
        return '#### failed to build some targets %s ####' % stamp

    def open_logs(self):
        self.logset = logs.LogSet(self.out_dir)
        for text in self.pending_notices:
            self.logset.build_line(text)
        self.pending_notices = []

    def run_scan(self):
        self.say('Scanning source directories...')
        started = time.monotonic()
        instance = scanner.Scanner(self.root, self.out_dir, rescan=self.args.rescan)

        def phase(name):
            if name == 'repositories':
                self.say('Checking repository state...')

        try:
            result = instance.scan(progress=phase)
        except scanner.ScanError as error:
            self.warn('error: source scan failed: %s' % error)
            return None
        self.metrics['scan_seconds'] = round(time.monotonic() - started, 3)
        for text in result.warnings:
            self.warn('warning: ' + text)
        for text in result.messages:
            self.say(text)
        for text in result.log:
            if self.logset:
                self.logset.build_line('scan: ' + text)
        if result.errors:
            for text in result.errors:
                self.warn('error: ' + text)
            return None
        return result

    def generate(self, scan_result, gn_path, reasons):
        if 'module registry changed' in reasons and scan_result.registry_changed:
            self.say('Updating module registry...')
        self.say('Generating Ninja build files...')
        for reason in reasons:
            if self.logset:
                self.logset.build_line('gn regeneration reason: ' + reason)
        started = time.monotonic()
        command = [str(gn_path), 'gen', '--root=%s' % self.root, str(self.build_dir)]
        result = subprocess.run(command, capture_output=True, text=True, cwd=self.root)
        self.metrics['gn_seconds'] = round(time.monotonic() - started, 3)
        if self.logset:
            self.logset.verbose_line('gn: %s' % ' '.join(command))
            self.logset.verbose_line(result.stdout + result.stderr)
        if result.returncode != 0:
            self.warn(result.stdout.rstrip() + '\n' + result.stderr.rstrip())
            self.warn('error: gn gen failed with status %d' % result.returncode)
            return False
        return True

    def ninja_command(self, ninja_path, fifo):
        command = [str(ninja_path)]
        if self.args.jobs is not None:
            command.append('-j%d' % self.args.jobs)
        if self.args.keep_going is not None:
            command.append('-k%d' % self.args.keep_going)
        if self.args.dry_run:
            command.append('-n')
        if fifo:
            command += ['--frontend_file', str(fifo)]
        command += self.args.targets
        return command

    def make_outputs(self, interactive):
        color = not self.args.no_color and not os.environ.get('NO_COLOR')
        if interactive:
            return terminal.SmartOutput(self.stdout, verbose=self.args.verbose, quiet=self.args.quiet, color=color)
        return terminal.PlainOutput(self.stdout, verbose=self.args.verbose, quiet=self.args.quiet)

    def run_ninja(self, ninja_path, structured):
        interactive = terminal.interactive_stream(self.stdout, self.args.no_interactive)
        if not structured:
            self.warn('Structured frontend unavailable: running stock ninja. '
                      'Build the patched one with build/frontend/ninja_build.py --fetch.')
            command = self.ninja_command(ninja_path, None)
            started = time.monotonic()
            code = subprocess.call(command, cwd=self.build_dir)
            self.metrics['ninja_seconds'] = round(time.monotonic() - started, 3)
            return code, False
        fifo = self.out_dir / ('.ninja_fifo.%d' % os.getpid())
        output = self.make_outputs(interactive)
        manager = status.StatusManager([output, self.logset], on_output_error=self.warn)
        reader = ninja_reader.NinjaReader(str(fifo), manager.handle, self.warn)
        reader.raw_sink = self.logset.record_progress
        reader.start()
        command = self.ninja_command(ninja_path, fifo)
        self.logset.verbose_line('ninja: ' + ' '.join(command))
        started = time.monotonic()
        interrupted = False
        process = subprocess.Popen(command, cwd=self.build_dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   text=True, errors='replace', bufsize=1)
        self.process = process
        relay = threading.Thread(target=self.relay_output, args=(process, output, manager), daemon=True)
        relay.start()
        try:
            while True:
                try:
                    code = process.wait(timeout=0.2)
                    break
                except subprocess.TimeoutExpired:
                    if self.sigterm.is_set() and process.poll() is None:
                        process.terminate()
        except KeyboardInterrupt:
            interrupted = True
            try:
                process.send_signal(signal.SIGINT)
            except OSError:
                pass
            try:
                code = process.wait(timeout=30)
            except subprocess.TimeoutExpired:
                process.kill()
                code = process.wait()
        relay.join(5)
        reader.close()
        self.metrics['ninja_seconds'] = round(time.monotonic() - started, 3)
        if code < 0:
            manager.cancel_running('ninja terminated by signal %d' % -code)
        elif manager.running:
            manager.cancel_running('ninja exited with actions still running')
        manager.finish()
        if reader.dropped:
            self.warn('warning: %d frontend events were dropped' % reader.dropped)
        self.metrics['actions_total'] = manager.total
        self.metrics['actions_finished'] = manager.finished
        self.metrics['actions_failed'] = manager.failed
        self.metrics['frames'] = reader.frames
        if interrupted or self.sigterm.is_set():
            return (code if code else 130), True
        return code, False

    def relay_output(self, process, output, manager):
        for line in process.stdout:
            text = line.rstrip('\n')
            if self.logset:
                self.logset.verbose_line('ninja stdout: ' + text)
            if hasattr(output, 'print_raw'):
                output.print_raw(text)
            else:
                output.write(text)

    def run(self):
        signal.signal(signal.SIGTERM, lambda signum, frame: self.sigterm.set())
        self.out_dir.mkdir(parents=True, exist_ok=True)
        self.open_logs()
        exit_code = 1
        interrupted = False
        try:
            exit_code, interrupted = self.execute()
        except KeyboardInterrupt:
            interrupted = True
            exit_code = 130
        finally:
            ok = exit_code == 0
            self.metrics['total_seconds'] = round(self.total_time(), 3)
            self.metrics['exit_status'] = exit_code
            self.metrics['build_dir'] = str(self.build_dir)
            line = self.finish_line(ok, interrupted)
            if not self.args.scan_only:
                self.stdout.write('\n' + line + '\n')
                self.stdout.flush()
            self.logset.build_line(line)
            self.logset.close(self.metrics)
        return exit_code

    def execute(self):
        scan_result = self.run_scan()
        if scan_result is None:
            return 1, False
        if self.args.scan_only:
            self.say('%d modules registered.' % len(scan_result.modules))
            return 0, False
        self.say('Checking build configuration...')
        gn_path = buildconfig.find_gn(self.root, self.args.gn)
        state = buildconfig.BuildState(self.out_dir / 'discovery', self.build_dir.relative_to(self.root)
                                       if self.build_dir.is_relative_to(self.root) else self.build_dir)
        if state.corrupted:
            self.warn('warning: discovery_state.json is corrupted; regenerating build files.')
        reasons = buildconfig.regeneration_reasons(self.build_dir, scan_result, state, self.args.force_gn)
        if state.corrupted:
            reasons.append('discovery state was corrupted')
        if reasons:
            if gn_path is None:
                self.warn('error: gn was not found; set OPENWAVE_GN or run build/bootstrap-gn.sh')
                return 1, False
            if not self.generate(scan_result, gn_path, reasons):
                return 1, False
            state.save(buildconfig.current_record(self.build_dir, scan_result))
        else:
            self.say('Build graph unchanged.')
        ninja_path, structured = buildconfig.find_ninja(self.root, self.args.ninja)
        if ninja_path is None:
            self.warn('error: ninja was not found')
            return 1, False
        if not self.args.quiet:
            self.stdout.write('\n')
        return self.run_ninja(ninja_path, structured)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    return Frontend(args).run()
