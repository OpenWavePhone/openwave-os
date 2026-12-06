#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHALLOW = ('llvm-project', 'linux', 'glibc')
WRAPS = 'gstreamer-wraps'


class SyncError(Exception):
    pass


def run(*command, cwd=None):
    result = subprocess.run([str(part) for part in command], cwd=cwd)
    if result.returncode:
        raise SyncError(f'{command[0]} failed with status {result.returncode}')


def output(*command):
    return subprocess.run([str(part) for part in command], capture_output=True, text=True).stdout.strip()


def digest(path):
    value = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            value.update(block)
    return value.hexdigest()


def populated(path):
    return path.is_dir() and any(path.iterdir())


def patched(directory, patch):
    return subprocess.run(['patch', '-d', str(directory), '-p1', '-R', '-f', '-s', '--dry-run', '-i', str(ROOT / patch)],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def apply(directory, patch):
    run('patch', '-d', directory, '-p1', '--forward', '-s', '-i', ROOT / patch)


def submodules():
    listing = output('git', 'config', '-f', ROOT / '.gitmodules', '--get-regexp', r'\.path$')
    return [line.split(None, 1)[1] for line in listing.splitlines()]


def staging(destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    path = Path(tempfile.mkdtemp(prefix=destination.name + '.partial-', dir=destination.parent))
    path.chmod(0o755)
    return path


def checked_out(directory):
    return (directory / '.git').exists() and any(child.name != '.git' for child in directory.iterdir())


def submodule(path, check):
    if checked_out(ROOT / path):
        wanted = output('git', '-C', ROOT, 'ls-tree', 'HEAD', path).split()[2]
        head = output('git', '-C', ROOT / path, 'rev-parse', 'HEAD')
        return (True, 'present') if head == wanted else (False, f'at {head[:10]}, this tree records {wanted[:10]}; left as it is')
    if check:
        return False, 'missing'
    if populated(ROOT / path) and not (ROOT / path / '.git').exists():
        raise SyncError('the folder has files but is not a checkout')
    depth = ['--depth', '1'] if path in SHALLOW else []
    run('git', '-C', ROOT, 'submodule', 'update', '--init', *depth, '--', path)
    return True, 'fetched'


def require_parent(destination):
    for path in submodules():
        if (ROOT / path) in destination.parents and not checked_out(ROOT / path):
            raise SyncError(f'fetch the {path} submodule first')


def existing(entry, destination):
    if 'git' in entry:
        if (destination / '.git').exists():
            head = output('git', '-C', destination, 'rev-parse', 'HEAD')
            if head != entry['commit']:
                return False, f'at {head[:10]}, pinned {entry["commit"][:10]}; left as it is'
        else:
            return False, 'present but not a Git checkout; left as it is'
    for patch in entry.get('patches', []):
        if not patched(destination, patch):
            return False, f'present without {patch}; left as it is'
    return True, 'present' if 'git' in entry else 'present, contents not rechecked'


def fetch_git(entry, destination):
    work = staging(destination)
    try:
        run('git', 'init', '-q', work)
        run('git', '-C', work, 'remote', 'add', 'origin', entry['git'])
        tag = entry.get('tag')
        reference = f'refs/tags/{tag}:refs/tags/{tag}' if tag else entry['commit']
        run('git', '-C', work, 'fetch', '-q', '--depth', '1', 'origin', reference)
        run('git', '-C', work, '-c', 'advice.detachedHead=false', 'checkout', '-q', '--detach',
            f'refs/tags/{tag}' if tag else 'FETCH_HEAD')
        head = output('git', '-C', work, 'rev-parse', 'HEAD')
        if head != entry['commit']:
            raise SyncError(f'{entry["git"]} gave {head}, pinned {entry["commit"]}')
        for patch in entry.get('patches', []):
            apply(work, patch)
        os.rename(work, destination)
    finally:
        if work.exists():
            shutil.rmtree(work)


def download(entry, archive):
    if archive.is_file():
        if digest(archive) != entry['sha256']:
            raise SyncError(f'{archive} does not match the pinned checksum')
        return
    archive.parent.mkdir(parents=True, exist_ok=True)
    partial = archive.with_name(archive.name + '.partial')
    run('curl', '-fL', '--retry', '3', '--silent', '--show-error', '--connect-timeout', '30',
        '--speed-limit', '10240', '--speed-time', '60', '--continue-at', '-', '-o', partial, entry['url'])
    found = digest(partial)
    if found != entry['sha256']:
        partial.unlink()
        raise SyncError(f'{entry["url"]} has checksum {found}, pinned {entry["sha256"]}')
    partial.rename(archive)


def extract(entry, archive, destination):
    work = staging(destination)
    try:
        run('tar', '--no-same-owner', '--no-same-permissions', '-xf', archive, '-C', work)
        source = work
        if entry['strip']:
            children = list(work.iterdir())
            if len(children) != 1 or not children[0].is_dir():
                raise SyncError(f'{archive.name} does not hold a single top folder')
            source = children[0]
        for patch in entry.get('patches', []):
            apply(source, patch)
        os.rename(source, destination)
    finally:
        if work.exists():
            shutil.rmtree(work)


def source(entry, triple, check):
    archive = ROOT / entry['archive'].format(triple=triple) if 'archive' in entry else None
    destination = ROOT / entry['directory'] if 'directory' in entry else None
    if destination is None:
        if archive.is_file():
            download(entry, archive)
            return True, 'present'
        if check:
            return False, 'missing'
        download(entry, archive)
        return True, 'fetched'
    if populated(destination):
        return existing(entry, destination)
    if check:
        return False, 'missing'
    require_parent(destination)
    if 'git' in entry:
        fetch_git(entry, destination)
    else:
        download(entry, archive)
        extract(entry, archive, destination)
    return True, 'fetched'


def wraps(entry, check):
    project = ROOT / entry['directory']
    if not (project / 'subprojects').is_dir():
        if check:
            return False, 'missing'
        raise SyncError('fetch gstreamer first')
    missing = []
    for name in entry['names']:
        wrap = project / 'subprojects' / f'{name}.wrap'
        if not wrap.is_file():
            raise SyncError(f'{wrap.name} is not part of this GStreamer')
        directory = name
        for line in wrap.read_text().splitlines():
            key, _, value = line.partition('=')
            if key.strip() == 'directory':
                directory = value.strip()
        if not populated(project / 'subprojects' / directory):
            missing.append(name)
    if missing and check:
        return False, 'missing ' + ' '.join(missing)
    if missing:
        run('meson', 'subprojects', 'download', '--sourcedir', project, *missing)
    return True, 'fetched' if missing else 'present'


def main():
    parser = argparse.ArgumentParser(prog='scripts/sync-sources.py')
    parser.add_argument('--check', action='store_true', help='report what is present without downloading anything')
    parser.add_argument('--only', action='append', default=[], metavar='NAME', help='limit to this item; may be repeated')
    parser.add_argument('--skip', action='append', default=[], metavar='NAME', help='leave this item out; may be repeated')
    arguments = parser.parse_args()
    manifest = json.loads((ROOT / 'scripts/sources.json').read_text())
    triple = os.environ.get('OPENWAVE_TARGET_TRIPLE') or 'x86_64-unknown-openwave'

    items = [(path, lambda path=path: submodule(path, arguments.check)) for path in submodules()]
    items += [(entry['name'], lambda entry=entry: source(entry, triple, arguments.check)) for entry in manifest['sources']]
    items.append((WRAPS, lambda: wraps(manifest['wraps'], arguments.check)))

    known = {name for name, _ in items}
    unknown = [name for name in arguments.only + arguments.skip if name not in known]
    if unknown:
        parser.error('unknown name: ' + ', '.join(unknown))

    problems = []
    for name, action in items:
        if (arguments.only and name not in arguments.only) or name in arguments.skip:
            continue
        try:
            good, message = action()
        except (SyncError, OSError) as error:
            good, message = False, f'failed: {error}'
        print(f'{"ok" if good else "!!"}  {name}: {message}', flush=True)
        if not good:
            problems.append(name)
    if problems:
        print(f'\n{len(problems)} need attention: {" ".join(problems)}', file=sys.stderr)
        sys.exit(1)
    print('\nAll selected sources are in place.')


if __name__ == '__main__':
    main()
