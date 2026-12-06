#!/usr/bin/env python3
import collections
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STATUS = '@@n %f %t '
ANSI = re.compile(r'\x1b\[[0-9;?]*[A-Za-z]')
NINJA = re.compile(r'^@@n (\d+) (\d+) (.*)$')
COMPILER = re.compile(r'^(?:libtool: (?:compile|link): )?\S*(?:clang|clang\+\+|gcc|g\+\+|/cc)(?=\s).*\s-o\s+(\S+)')
ARCHIVER = re.compile(r'^\S*(?:llvm-ar|/ar)\s+\S+\s+(\S+)')
KBUILD = re.compile(r'^\s{2}(CC|CXX|AS|LD|AR|HOSTCC|HOSTLD|OBJCOPY)(?:\s\[M\])?\s+(\S+)$')
DIAGNOSTIC = re.compile(r'\b(?:fatal error|error|warning)\b|^FAILED:|^In file included|: In |\*\*\*', re.IGNORECASE)
CHATTER = re.compile(r'^(?:-- |Installing |ninja: |make(?:\[\d+\])?: (?:Entering|Leaving|Nothing)|checking )')


def make_action(line):
    match = COMPILER.match(line)
    if match:
        return ('Compiling' if re.search(r'\s-c(?=\s)', line) else 'Linking'), match.group(1)
    match = ARCHIVER.match(line)
    if match:
        return 'Archiving', match.group(1)
    match = KBUILD.match(line)
    if match:
        return ('Linking' if match.group(1).endswith(('LD', 'AR')) else 'Compiling'), match.group(2)
    return None


def folder(part, path, keep_parents):
    parents = []
    for piece in Path(path).parts[:-1]:
        if piece == 'CMakeFiles' or piece.endswith('.p'):
            break
        if piece not in ('/', '..', '.'):
            parents.append(piece)
    if not keep_parents:
        parents = parents[-1:]
    return '/'.join([part, *parents])


def describe(part, description):
    words = description.split()
    if not words:
        return part
    if words[0] in ('Building', 'Compiling') and 'object' in words:
        return f'Compiling {folder(part, words[-1], True)}'
    if words[0] == 'Linking':
        return f'Linking {part}/{Path(words[-1]).name}'
    return f'Generating {part}'


class Display:
    def __init__(self, name, stream):
        self.stream = stream
        self.live = stream.isatty() and os.environ.get('TERM') != 'dumb'
        self.part = name
        self.done = 0
        self.part_done = 0
        self.estimate = 0
        self.remaining = None
        self.last = 0
        self.planned = {}
        self.started = set()
        self.block = []
        self.shown = False
        self.text = ''

    def counter(self):
        current = self.remaining if self.remaining is not None else max(self.estimate - self.part_done, 0)
        total = self.done + current + sum(self.planned.values())
        return f'[{self.done}/{total}]'

    def status(self, text):
        self.text = f'{self.counter()} {text}'
        if self.live:
            width = max(shutil.get_terminal_size().columns - 1, 20)
            self.stream.write('\r\x1b[K' + self.text[:width])
        else:
            self.stream.write(self.text + '\n')
        self.stream.flush()

    def above(self, lines):
        if self.live:
            self.stream.write('\r\x1b[K')
        for line in lines:
            self.stream.write(line + '\n')
        if self.live and self.text:
            width = max(shutil.get_terminal_size().columns - 1, 20)
            self.stream.write(self.text[:width])
        self.stream.flush()

    def flush_block(self):
        lines, self.block = self.block, []
        for index, line in enumerate(lines):
            if DIAGNOSTIC.search(ANSI.sub('', line)):
                self.above(lines[index:])
                self.shown = True
                return

    def feed(self, line):
        plain = ANSI.sub('', line)
        if plain.startswith('@@plan '):
            label, _, count = plain[len('@@plan '):].rpartition(' ')
            if label not in self.started and count.isdigit():
                self.planned[label] = int(count)
            return
        if plain.startswith('@@part '):
            self.flush_block()
            self.part = plain[len('@@part '):]
            self.started.add(self.part)
            self.estimate = self.planned.pop(self.part, 0)
            self.part_done, self.remaining, self.last = 0, None, 0
            self.status(f'Preparing {self.part}')
            return
        match = NINJA.match(plain)
        if match:
            self.flush_block()
            finished, total = int(match.group(1)), int(match.group(2))
            if finished < self.last:
                self.last = 0
            self.done += finished - self.last
            self.part_done += finished - self.last
            self.last, self.remaining = finished, total - finished
            self.status(describe(self.part, match.group(3)))
            return
        action = make_action(plain)
        if action:
            self.flush_block()
            self.done += 1
            self.part_done += 1
            self.remaining = None
            verb, output = action
            relative = os.path.relpath(output, ROOT) if os.path.isabs(output) else output
            self.status(f'{verb} {folder(self.part, relative, not os.path.isabs(output))}')
            return
        if CHATTER.match(plain):
            self.flush_block()
            if plain.startswith(('-- ', 'checking ')):
                installing = plain.startswith(('-- Install', '-- Up-to-date'))
                text = f'{"Installing" if installing else "Configuring"} {self.part}'
                if f'{self.counter()} {text}' != self.text:
                    self.status(text)
            return
        self.block.append(line)

    def close(self):
        self.flush_block()
        if self.live and self.text:
            self.stream.write('\r\x1b[K')
        self.stream.flush()


def run(name, command):
    if os.environ.get('OPENWAVE_VERBOSE') == '1':
        os.execvp(command[0], command)
    log_path = ROOT / 'out/logs' / f'{name}.log'
    log_path.parent.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ, NINJA_STATUS=STATUS, OPENWAVE_PROGRESS='1')
    display = Display(name, sys.stdout)
    tail = collections.deque(maxlen=40)
    began = time.monotonic()
    with open(log_path, 'w', encoding='utf-8', errors='replace') as log:
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=environment)
        for raw in process.stdout:
            line = raw.decode('utf-8', 'replace').rstrip('\r\n')
            log.write(line + '\n')
            log.flush()
            if not line.startswith('@@plan ') and not line.startswith('@@part '):
                tail.append(NINJA.sub(r'[\1/\2] \3', line))
            display.feed(line)
        status = process.wait()
    display.close()
    seconds = int(time.monotonic() - began)
    took = f'{seconds // 60}m{seconds % 60:02d}s' if seconds >= 60 else f'{seconds}s'
    relative = os.path.relpath(log_path, ROOT)
    if status:
        if not display.shown:
            sys.stdout.write('\n'.join(tail) + '\n')
        print(f'{name} FAILED after {took}. Full log: {relative}', flush=True)
    else:
        print(f'{display.counter()} {name} done in {took}. Full log: {relative}', flush=True)
    return status if status >= 0 else 128 - status


def main():
    arguments = sys.argv[1:]
    if arguments == ['--count']:
        print(sum(1 for line in sys.stdin if make_action(line.rstrip('\n'))))
        return 0
    if len(arguments) < 3 or arguments[1] != '--':
        print('Usage: scripts/progress.py NAME -- COMMAND [ARGUMENT...]', file=sys.stderr)
        return 2
    try:
        return run(arguments[0], arguments[2:])
    except KeyboardInterrupt:
        print('\ninterrupted', file=sys.stderr)
        return 130


if __name__ == '__main__':
    sys.exit(main())
