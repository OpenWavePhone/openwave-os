import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / 'build' / 'prebuilts' / 'manifest.json'
PATCHES = ROOT / 'patches' / 'ninja-aosp'


def load_pin(manifest=MANIFEST):
    return json.loads(Path(manifest).read_text())['sources']['ninja']


def default_out(root=ROOT):
    return Path(root) / load_pin()['install_dir']


def fingerprint(pin, patches=PATCHES):
    digest = hashlib.sha256()
    for patch in sorted(Path(patches).glob('*.patch')):
        digest.update(patch.name.encode() + b'\0' + patch.read_bytes() + b'\0')
    return '%s %s\n' % (pin['commit'], digest.hexdigest())


def supports_frontend(binary, version):
    try:
        usage = subprocess.run([str(binary), '--help'], capture_output=True, text=True, timeout=20)
        reported = subprocess.run([str(binary), '--version'], capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return False
    return 'frontend_file' in usage.stdout + usage.stderr and reported.stdout.strip() == version


def git(source, *args, check=True):
    return subprocess.run(['git', '-C', str(source), *args], check=check, capture_output=True, text=True)


def has_commit(source, commit):
    return (source / '.git').is_dir() and git(source, 'cat-file', '-e', commit + '^{commit}', check=False).returncode == 0


def build(args):
    pin = load_pin()
    out = Path(args.out) if args.out else default_out()
    source = out / 'src'
    binary = out / 'bin' / 'ninja'
    stamp = out / '.stamp'
    wanted = fingerprint(pin)
    if not args.force and stamp.is_file() and stamp.read_text() == wanted and supports_frontend(binary, pin['version']):
        print('AOSP ninja %s already built: %s' % (pin['commit'][:12], binary))
        return 0
    if not has_commit(source, pin['commit']):
        if not args.fetch:
            print('AOSP ninja source is not present; run with --fetch to download commit %s from\n  %s'
                  % (pin['commit'], pin['url']), file=sys.stderr)
            return 2
        source.mkdir(parents=True, exist_ok=True)
        git(source, 'init', '-q')
        print('fetching %s %s' % (pin['url'], pin['commit']))
        fetched = git(source, 'fetch', '-q', '--depth', '1', pin['url'], pin['commit'], check=False)
        if fetched.returncode != 0:
            print('fetch failed: %s' % fetched.stderr.strip(), file=sys.stderr)
            return 2
    git(source, 'checkout', '-q', '-f', pin['commit'])
    git(source, 'clean', '-q', '-f', '-d', '-x')
    head = git(source, 'rev-parse', 'HEAD').stdout.strip()
    if head != pin['commit']:
        print('source is at %s, not the pinned %s' % (head, pin['commit']), file=sys.stderr)
        return 2
    for patch in sorted(PATCHES.glob('*.patch')):
        git(source, 'apply', str(patch))
    built = subprocess.run([sys.executable, 'configure.py', '--bootstrap'], cwd=source, capture_output=True, text=True)
    if built.returncode != 0:
        print(built.stdout[-4000:] + built.stderr[-4000:], file=sys.stderr)
        return 1
    binary.parent.mkdir(parents=True, exist_ok=True)
    partial = binary.with_name('ninja.part')
    shutil.copy2(source / 'ninja', partial)
    partial.replace(binary)
    if not supports_frontend(binary, pin['version']):
        print('built ninja does not report --frontend_file and version %s' % pin['version'], file=sys.stderr)
        return 1
    stamp.write_text(wanted)
    print('built %s' % binary)
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description='Build the pinned AOSP Ninja used by build-openwave.')
    parser.add_argument('--out')
    parser.add_argument('--fetch', action='store_true')
    parser.add_argument('--force', action='store_true')
    return build(parser.parse_args(argv))


if __name__ == '__main__':
    sys.exit(main())
