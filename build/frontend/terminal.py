import os
import re
import shutil
import signal
import sys
import threading
import time

from . import protocol
from .status import StatusOutput


ESCAPE_SEQUENCE = re.compile(r'\x1b(?:\[[0-?]*[ -/]*[@-~]|\][^\x07\x1b]*(?:\x07|\x1b\\)|[@-_])')


def strip_escapes(text):
    return ESCAPE_SEQUENCE.sub('', text)


def duration_text(seconds):
    seconds = max(0, int(seconds))
    return '%02d:%02d' % (seconds // 60, seconds % 60)


def progress_prefix(counts):
    return '[%3d%% %d/%d] ' % (counts.percent, counts.finished, counts.total)


def terminal_size(stream):
    try:
        size = os.get_terminal_size(stream.fileno())
        return size.columns, size.lines
    except (OSError, ValueError, AttributeError):
        size = shutil.get_terminal_size((0, 0))
        if size.columns and size.lines:
            return size.columns, size.lines
        return None


def elide(text, width):
    if width > 0 and len(text) > width:
        return text[:width]
    return text


class Ansi:
    clear_line = '\x1b[K'
    reset = '\x1b[0m'
    bold = '\x1b[1m'
    red = '\x1b[31m'
    yellow = '\x1b[33m'
    hide_cursor = '\x1b[?25l'
    show_cursor = '\x1b[?25h'
    reset_margins = '\x1b[r'

    @staticmethod
    def cursor(row, column):
        return '\x1b[%d;%dH' % (row, column)

    @staticmethod
    def margins(top, bottom):
        return '\x1b[%d;%dr' % (top, bottom)

    @staticmethod
    def pan_down(lines):
        return '\x1b[%dS' % lines


def failure_block(result, verbose):
    lines = ['FAILED: %s' % result.action.description]
    if result.action.command:
        lines.append(result.action.command)
    if result.output:
        lines.append(result.output.rstrip('\n'))
    return '\n'.join(lines)


def output_block(result):
    return result.output.rstrip('\n')


class PlainOutput(StatusOutput):
    def __init__(self, stream, verbose=False, quiet=False):
        self.stream = stream
        self.verbose = verbose
        self.quiet = quiet
        self.lock = threading.Lock()

    def write(self, text):
        text = strip_escapes(text)
        with self.lock:
            self.stream.write(text if text.endswith('\n') else text + '\n')
            self.stream.flush()

    def start_action(self, action, counts):
        if action.console and not self.quiet:
            line = action.command if self.verbose and action.command else action.description
            self.write(progress_prefix(counts) + line.split('\n', 1)[0])
            action.header_printed = True

    def finish_action(self, result, counts):
        if result.failed:
            self.write(failure_block(result, self.verbose))
            return
        if not self.quiet and not result.action.header_printed:
            line = result.action.command if self.verbose and result.action.command else result.action.description
            self.write(progress_prefix(counts) + line)
        if result.output.strip():
            self.write(output_block(result))

    def message(self, level, text):
        if level == protocol.LEVEL_DEBUG:
            return
        if level == protocol.LEVEL_INFO:
            if not self.quiet:
                self.write('ninja: ' + text)
            return
        prefix = 'warning: ' if level == protocol.LEVEL_WARNING else 'error: '
        self.write('ninja: ' + prefix + text)

    def notice(self, text):
        if not self.quiet:
            self.write(text)


class SmartOutput(StatusOutput):
    def __init__(self, stream, size_provider=None, verbose=False, quiet=False, color=True,
                 requested_height=None, install_signals=True):
        self.stream = stream
        self.verbose = verbose
        self.quiet = quiet
        self.color = color
        self.size_provider = size_provider or (lambda: terminal_size(stream))
        self.lock = threading.RLock()
        self.width, self.height = self.size_provider() or (80, 24)
        self.requested_height = requested_height
        self.table_height = 0
        self.status_text = ''
        self.status_printed = False
        self.pending_newline = False
        self.dirty = False
        self.running = []
        self.closed = False
        self.last_draw = 0.0
        self.failed_seen = False
        self.after_failure = 0
        self.stop = threading.Event()
        self.ticker = None
        self.previous_winch = None
        self.install_signals = install_signals
        self.compute_table_height()
        for _ in range(self.table_height):
            self.stream.write('\n')
        self.stream.write(Ansi.hide_cursor)
        self.draw_table()
        self.ticker = threading.Thread(target=self.tick, name='status-ticker', daemon=True)
        self.ticker.start()
        if install_signals and threading.current_thread() is threading.main_thread():
            try:
                self.previous_winch = signal.signal(signal.SIGWINCH, self.on_winch)
            except (ValueError, OSError):
                self.previous_winch = None

    def compute_table_height(self):
        height = self.requested_height
        if not height:
            height = self.height // 4
            height = max(2, min(10, height))
        self.table_height = max(1, min(height, self.height - 1))

    def tick(self):
        last_second = -1
        while not self.stop.wait(0.2):
            with self.lock:
                if self.closed:
                    return
                second = int(time.monotonic())
                if self.dirty or second != last_second:
                    last_second = second
                    self.draw_table()

    def on_winch(self, signum, frame):
        with self.lock:
            if self.closed:
                return
            self.update_size()
            self.draw_table()

    def update_size(self):
        size = self.size_provider()
        if not size:
            return
        old_scrolling = self.height - self.table_height
        self.width, self.height = size
        self.compute_table_height()
        scrolling = self.height - self.table_height
        if scrolling < old_scrolling:
            pan = min(old_scrolling - scrolling, self.table_height)
            self.stream.write(Ansi.pan_down(pan))

    def refresh(self):
        if time.monotonic() - self.last_draw >= 0.1:
            self.draw_table()
        else:
            self.dirty = True

    def draw_table(self):
        self.last_draw = time.monotonic()
        self.dirty = False
        scrolling = self.height - self.table_height
        out = [Ansi.margins(1, scrolling)]
        now = time.monotonic()
        for line in range(self.table_height):
            out.append(Ansi.cursor(scrolling + 1 + line, 1))
            if line == 0:
                if self.status_text:
                    text = elide(self.status_text, self.width)
                    out.append((Ansi.bold + text + Ansi.reset) if self.color else text)
            elif line - 1 < len(self.running):
                action = self.running[line - 1]
                seconds = int(round(now - action.started))
                color = ''
                if self.color:
                    if seconds >= 60:
                        color = Ansi.red + Ansi.bold
                    elif seconds >= 30:
                        color = Ansi.yellow + Ansi.bold
                stamp = '[%2d:%02d ] ' % (seconds // 60, seconds % 60)
                label = action.command if self.verbose and action.command else action.description
                label = elide(label.split('\n', 1)[0], self.width - len(stamp))
                if color:
                    out.append(color + stamp.rstrip() + Ansi.reset + ' ' + label)
                else:
                    out.append(stamp + label)
            out.append(Ansi.clear_line)
        out.append(Ansi.cursor(scrolling, 1))
        self.stream.write(''.join(out))
        self.stream.flush()

    def print_text(self, text):
        if not self.color:
            text = strip_escapes(text)
        if self.pending_newline:
            self.stream.write('\n')
        self.stream.write(text.rstrip('\n'))
        self.pending_newline = True
        self.stream.flush()

    def start_action(self, action, counts):
        with self.lock:
            self.running.append(action)
            if not self.quiet:
                line = action.command if self.verbose and action.command else action.description
                self.status_text = (progress_prefix(counts) + line).split('\n', 1)[0]
                self.status_printed = False
            self.refresh()

    def finish_action(self, result, counts):
        with self.lock:
            if result.action in self.running:
                self.running.remove(result.action)
            line = result.action.command if self.verbose and result.action.command else result.action.description
            if not self.quiet:
                self.status_text = (progress_prefix(counts) + line).split('\n', 1)[0]
                self.status_printed = False
            self.refresh()
            if result.failed:
                self.failed_seen = True
                self.print_text(failure_block(result, self.verbose))
            elif result.output.strip():
                if self.failed_seen:
                    self.after_failure += 1
                else:
                    if not self.quiet:
                        self.print_text(self.status_text)
                        self.status_printed = True
                    self.print_text(output_block(result))

    def message(self, level, text):
        with self.lock:
            if level == protocol.LEVEL_DEBUG:
                return
            if level == protocol.LEVEL_INFO:
                if not self.quiet:
                    self.print_text('ninja: ' + text)
                return
            prefix = 'warning: ' if level == protocol.LEVEL_WARNING else 'error: '
            self.print_text('ninja: ' + prefix + text)

    def notice(self, text):
        with self.lock:
            if not self.quiet:
                self.print_text(text)

    def print_raw(self, text):
        with self.lock:
            self.print_text(text)

    def finish(self, counts):
        with self.lock:
            if self.closed:
                return
            self.stop.set()
            if self.previous_winch is not None:
                try:
                    signal.signal(signal.SIGWINCH, self.previous_winch)
                except (ValueError, OSError):
                    pass
            if self.after_failure:
                noun = 'action' if self.after_failure == 1 else 'actions'
                self.print_text('%d %s completed after the action that failed. See verbose.log.gz for their output.'
                                % (self.after_failure, noun))
            last = '' if self.status_printed else self.status_text
            self.status_text = ''
            self.running = []
            self.draw_table()
            self.stream.write(Ansi.reset_margins)
            below = self.height - self.table_height + (1 if self.pending_newline else 0)
            self.stream.write(Ansi.cursor(below, 1))
            if last:
                self.stream.write(elide(last, self.width) + '\n')
            self.stream.write(Ansi.show_cursor)
            self.stream.flush()
            self.closed = True

    def restore(self):
        with self.lock:
            if self.closed:
                return
            self.stop.set()
            self.stream.write(Ansi.reset_margins + Ansi.cursor(self.height, 1) + '\n' + Ansi.show_cursor)
            self.stream.flush()
            self.closed = True


def interactive_stream(stream, force_plain=False):
    if force_plain:
        return False
    if os.environ.get('CI') or os.environ.get('TERM') in (None, '', 'dumb'):
        return False
    try:
        return stream.isatty() and terminal_size(stream) is not None
    except (OSError, ValueError, AttributeError):
        return False
