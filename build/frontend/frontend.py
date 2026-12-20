import argparse
import fcntl
import hashlib
import os
import shutil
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
    parser.add_argument('--accept-full-rebuild', action='store_true')
    parser.add_argument('--root', default=str(ROOT))
    parser.add_argument('--out-dir')
    return parser.parse_args(argv)


def try_lock(path):
    path.parent.mkdir(parents=True, exist_ok=True)
    handle = open(path, 'a')
    try:
        fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        handle.close()
        return None
    return handle


def remove_stale_fifos(out_dir):
    for fifo in Path(out_dir).glob('.ninja_fifo.*'):
        owner = fifo.name.rsplit('.', 1)[-1]
        if not owner.isdigit() or int(owner) == os.getpid() or not os.path.exists('/proc/%s' % owner):
            try:
                fifo.unlink()
            except OSError:
                pass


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
        self.signal_number = signal.SIGTERM
        self.process = None
        self.counts = None
        self.locks = []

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
            counts = self.counts
            prefix = terminal.progress_prefix(counts) if counts and counts.total else ''
            return '%sBuild completed successfully %s' % (prefix, stamp)
        return '#### failed to build some targets %s ####' % stamp

    def open_logs(self):
        directory = self.out_dir
        shared = try_lock(self.out_dir / 'locks' / 'logs.lock')
        if shared:
            self.locks.append(shared)
        else:
            key = hashlib.sha256(str(self.build_dir).encode()).hexdigest()[:12]
            directory = self.out_dir / ('logs-' + key)
            self.stdout.write('Another build is writing the shared logs; this build logs to %s\n' % directory)
        self.logset = logs.LogSet(directory)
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
        command += ['--frontend_file', str(fifo)]
        command += self.args.targets
        return command

    def make_outputs(self, interactive):
        color = not self.args.no_color and not os.environ.get('NO_COLOR')
        if interactive:
            return terminal.SmartOutput(self.stdout, verbose=self.args.verbose, quiet=self.args.quiet, color=color)
        return terminal.PlainOutput(self.stdout, verbose=self.args.verbose, quiet=self.args.quiet)

    def check_build_log(self, ninja_path):
        limit = buildconfig.ninja_log_limit(ninja_path)
        found = buildconfig.build_log_version(self.build_dir)
        if limit is None or found is None or found <= limit:
            return True
        if not self.args.accept_full_rebuild:
            self.warn('error: %s was last built by a newer Ninja (build log v%d; AOSP Ninja writes v%d).\n'
                      'AOSP Ninja cannot compare those command hashes and would rebuild everything in it.\n'
                      'Pass --accept-full-rebuild to do that, or choose another directory with -C.'
                      % (self.build_dir, found, limit))
            return False
        if not self.args.dry_run:
            log = self.build_dir / '.ninja_log'
            kept = log.with_name('.ninja_log.v%d' % found)
            os.replace(log, kept)
            self.say('Kept the old build log as %s; everything will be rebuilt.' % kept)
        return True

    def run_ninja(self, ninja_path):
        if not self.check_build_log(ninja_path):
            return 1, False
        interactive = terminal.interactive_stream(self.stdout, self.args.no_interactive)
        remove_stale_fifos(self.out_dir)
        fifo = self.out_dir / ('.ninja_fifo.%d' % os.getpid())
        output = self.make_outputs(interactive)
        manager = status.StatusManager([output, self.logset], on_output_error=self.warn)
        reader = ninja_reader.NinjaReader(str(fifo), manager.handle, self.warn)
        reader.raw_sink = self.logset.record_progress
        reader.start()
        command = self.ninja_command(ninja_path, fifo)
        self.logset.verbose_line('ninja: ' + ' '.join(command))
        if shutil.which('setpriv'):
            command = ['setpriv', '--pdeathsig', 'TERM', '--'] + command
        started = time.monotonic()
        interrupted = False
        process = subprocess.Popen(command, cwd=self.build_dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   text=True, errors='replace', bufsize=1)
        relay = threading.Thread(target=self.relay_output, args=(process, output, manager), daemon=True)
        relay.start()
        self.process = process
        try:
            forwarded = None
            while True:
                try:
                    code = process.wait(timeout=0.2)
                    break
                except subprocess.TimeoutExpired:
                    if not self.sigterm.is_set():
                        continue
                    if forwarded is None:
                        forwarded = time.monotonic()
                        process.terminate()
                    elif time.monotonic() - forwarded > 30:
                        process.kill()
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
        stopped = interrupted or self.sigterm.is_set()
        if code < 0:
            manager.cancel_running('ninja terminated by signal %d' % -code)
        elif manager.running:
            manager.cancel_running('ninja exited with actions still running')
        manager.finish()
        if code == 0 and not stopped and manager.build_started and not manager.build_finished:
            self.warn('warning: the frontend stream ended before Ninja reported the end of the build')
        if reader.dropped:
            self.warn('warning: %d frontend events were dropped' % reader.dropped)
        self.counts = manager.counts()
        self.metrics['actions_total'] = manager.total
        self.metrics['actions_finished'] = manager.finished
        self.metrics['actions_failed'] = manager.failed
        self.metrics['frames'] = reader.frames
        if stopped:
            return (130 if interrupted else 128 + self.signal_number), True
        return (128 - code if code < 0 else code), False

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
        def stop(signum, frame):
            self.signal_number = signum
            self.sigterm.set()

        for number in (signal.SIGTERM, signal.SIGHUP):
            signal.signal(number, stop)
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
        key = hashlib.sha256(str(self.build_dir).encode()).hexdigest()[:12]
        build_lock = try_lock(self.out_dir / 'locks' / ('build-%s.lock' % key))
        if build_lock is None:
            self.warn('error: another build-openwave is already building %s' % self.build_dir)
            return 1, False
        self.locks.append(build_lock)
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
        ninja_path = buildconfig.find_ninja(self.root, self.args.ninja)
        if ninja_path is None:
            self.warn('error: AOSP Ninja was not found. Build it with: '
                      'python3 build/frontend/ninja_build.py --fetch')
            return 1, False
        if not self.args.quiet:
            self.stdout.write('\n')
        return self.run_ninja(ninja_path)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    return Frontend(args).run()
