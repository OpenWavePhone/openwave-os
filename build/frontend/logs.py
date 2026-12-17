import gzip
import json
import os
import queue
import re
import threading
import time
from pathlib import Path

from . import protocol
from .status import StatusOutput

SECRET_PATTERNS = [
    re.compile(r'(?i)((?:token|passwd|password|secret|api[_-]?key|authorization|credential)s?[=:]\s*(?:(?:bearer|basic)\s+)?)(\S+)'),
    re.compile(r'(?i)(bearer\s+)(\S+)'),
    re.compile(r'(?i)(\b[a-z][a-z0-9+.-]*://[^/\s:@]+:)([^@\s/]+)(@)'),
]

SENSITIVE_ENV = re.compile(r'(?i)(token|passwd|password|secret|key|credential|auth)')


def redact(text):
    for pattern in SECRET_PATTERNS:
        if pattern.groups == 3:
            text = pattern.sub(lambda m: m.group(1) + '<redacted>' + m.group(3), text)
        else:
            text = pattern.sub(lambda m: m.group(1) + '<redacted>', text)
    return text


def safe_environment(environ):
    return {key: value for key, value in environ.items() if not SENSITIVE_ENV.search(key)}


class LogSet(StatusOutput):
    def __init__(self, out_dir, trace=True, queue_limit=100000):
        self.dir = Path(out_dir)
        self.dir.mkdir(parents=True, exist_ok=True)
        self.queue = queue.Queue(maxsize=queue_limit)
        self.dropped = 0
        self.failed_actions = []
        self.action_times = []
        self.started = time.time()
        self.trace_events = []
        self.trace = trace
        self.paths = {
            'build': self.dir / 'build.log',
            'error': self.dir / 'error.log',
            'verbose': self.dir / 'verbose.log.gz',
            'trace': self.dir / 'build.trace.gz',
            'progress': self.dir / 'build_progress.pb',
            'metrics': self.dir / 'build_metrics.json',
        }
        for key in ('build', 'error', 'verbose', 'trace', 'progress'):
            self.rotate(self.paths[key])
        self.files = {
            'build': open(self.paths['build'], 'w', encoding='utf-8', errors='replace'),
            'error': open(self.paths['error'], 'w', encoding='utf-8', errors='replace'),
            'verbose': gzip.open(self.paths['verbose'], 'wt', encoding='utf-8', errors='replace'),
            'progress': open(self.paths['progress'], 'wb'),
        }
        self.progress_lock = threading.Lock()
        self.writer = threading.Thread(target=self.run, name='log-writer', daemon=True)
        self.writer.start()

    def rotate(self, path):
        if path.exists():
            previous = path.with_name(path.name + '.old')
            try:
                os.replace(path, previous)
            except OSError:
                pass

    def put(self, kind, text):
        try:
            self.queue.put_nowait((kind, text))
        except queue.Full:
            self.dropped += 1

    def run(self):
        while True:
            item = self.queue.get()
            if item is None:
                return
            kind, text = item
            try:
                self.files[kind].write(text)
            except (OSError, ValueError):
                pass

    def stamp(self):
        return time.strftime('%H:%M:%S')

    def build_line(self, text):
        self.put('build', '%s %s\n' % (self.stamp(), text))

    def verbose_line(self, text):
        self.put('verbose', '%s %s\n' % (self.stamp(), redact(text)))

    def error_line(self, text):
        self.put('error', redact(text).rstrip('\n') + '\n')

    def record_progress(self, payload):
        data = bytearray()
        value = len(payload)
        while value >= 0x80:
            data.append((value & 0x7F) | 0x80)
            value >>= 7
        data.append(value)
        data.extend(payload)
        with self.progress_lock:
            self.files['progress'].write(bytes(data))

    def notice(self, text):
        self.build_line(text)
        self.verbose_line(text)

    def start_action(self, action, counts):
        self.verbose_line('START %d %s' % (action.id, action.description))
        if action.command:
            self.verbose_line('  command: ' + action.command)

    def finish_action(self, result, counts):
        action = result.action
        self.action_times.append((action.description, result.duration, result.status))
        self.build_line('[%3d%% %d/%d] %s (%.2fs)%s' % (
            counts.percent, counts.finished, counts.total, action.description, result.duration,
            '' if not result.failed else ' FAILED status %d' % result.status))
        self.verbose_line('FINISH %d status=%d %.3fs %s' % (action.id, result.status, result.duration, action.description))
        if result.output:
            self.verbose_line('  output:\n' + result.output)
        if result.failed:
            self.failed_actions.append(action.description)
            self.error_line('FAILED: %s' % action.description)
            if action.command:
                self.error_line(action.command)
            if result.output:
                self.error_line(result.output)
        elif result.output.strip():
            self.error_line('WARNINGS from %s' % action.description)
            self.error_line(result.output)
        if self.trace:
            self.trace_events.append({
                'name': action.description, 'ph': 'X', 'pid': 1, 'tid': action.slot,
                'ts': action.start_ms * 1000, 'dur': int(result.duration * 1000000),
                'args': {'status': result.status, 'outputs': action.outputs[:4]}})

    def message(self, level, text):
        names = {protocol.LEVEL_INFO: 'info', protocol.LEVEL_WARNING: 'warning',
                 protocol.LEVEL_ERROR: 'error', protocol.LEVEL_DEBUG: 'debug'}
        label = names.get(level, 'info')
        self.build_line('ninja %s: %s' % (label, text))
        self.verbose_line('ninja %s: %s' % (label, text))
        if level >= protocol.LEVEL_WARNING and level != protocol.LEVEL_DEBUG:
            self.error_line('ninja %s: %s' % (label, text))

    def close(self, metrics):
        self.queue.put(None)
        self.writer.join(10)
        for key in ('build', 'error', 'verbose'):
            try:
                self.files[key].close()
            except (OSError, ValueError):
                pass
        with self.progress_lock:
            try:
                self.files['progress'].close()
            except OSError:
                pass
        if self.trace:
            body = json.dumps({'traceEvents': self.trace_events, 'displayTimeUnit': 'ms'})
            with gzip.open(self.paths['trace'], 'wt') as stream:
                stream.write(body)
        metrics = dict(metrics)
        metrics['schema'] = 1
        metrics['dropped_log_lines'] = self.dropped
        metrics['failed_actions'] = self.failed_actions
        ordered = sorted(self.action_times, key=lambda item: -item[1])[:20]
        metrics['slowest_actions'] = [{'description': d, 'seconds': round(s, 3), 'status': st} for d, s, st in ordered]
        tmp = self.paths['metrics'].with_name('build_metrics.json.tmp')
        tmp.write_text(json.dumps(metrics, indent=1, sort_keys=True) + '\n')
        os.replace(tmp, self.paths['metrics'])
