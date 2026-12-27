#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path


def file_digest(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def write_stamp(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def download(url, archive, expected):
    if archive.is_file() and file_digest(archive) == expected:
        return
    archive.parent.mkdir(parents=True, exist_ok=True)
    partial = archive.with_name(archive.name + '.partial')
    with urllib.request.urlopen(url) as response, open(partial, 'wb') as stream:
        shutil.copyfileobj(response, stream)
    actual = file_digest(partial)
    if actual != expected:
        partial.unlink()
        raise SystemExit(f'sha256 mismatch for {url}: expected {expected}, got {actual}')
    os.replace(partial, archive)


def extract(archive, destination, strip):
    shutil.rmtree(destination, ignore_errors=True)
    destination.mkdir(parents=True)
    with tarfile.open(archive) as bundle:
        members = []
        for member in bundle.getmembers():
            parts = Path(member.name).parts[strip:]
            if not parts:
                continue
            member.name = '/'.join(parts)
            members.append(member)
        bundle.extractall(destination, members=members, filter='data')


def fetch(arguments):
    archive = Path(arguments.archive_dir) / Path(arguments.url.split('?')[0]).name
    destination = Path(arguments.destination)
    marker = destination / '.openwave-fetched'
    if marker.is_file() and marker.read_text().strip() == arguments.sha256:
        write_stamp(arguments.stamp, arguments.sha256 + '\n')
        return
    download(arguments.url, archive, arguments.sha256)
    extract(archive, destination, arguments.strip)
    marker.write_text(arguments.sha256 + '\n')
    write_stamp(arguments.stamp, arguments.sha256 + '\n')
    print(f'fetched {archive.name}')


def selected(source, include):
    for entry in sorted(Path(source).iterdir()):
        if entry.name == '.git':
            continue
        if include and entry.is_dir() and not entry.is_symlink() and entry.name not in include:
            continue
        yield entry


def fingerprint(source, patches, strip, include, autoreconf=''):
    digest = hashlib.sha256()
    digest.update(str(strip).encode())
    digest.update(json.dumps(sorted(include)).encode())
    if autoreconf:
        digest.update(f'autoreconf {autoreconf}'.encode())
    for patch in patches:
        digest.update(file_digest(patch).encode())
    for entry in selected(source, include):
        paths = [entry]
        if entry.is_dir() and not entry.is_symlink():
            paths = []
            for directory, names, files in os.walk(entry):
                names[:] = sorted(name for name in names if name != '.git')
                paths += [Path(directory, name) for name in sorted(files)]
        for path in paths:
            status = path.lstat()
            digest.update(f'{path}\0{status.st_size}\0{int(status.st_mtime)}\0'.encode())
    return digest.hexdigest()


def apply_patches(arguments):
    source = Path(arguments.source)
    destination = Path(arguments.destination)
    marker = destination / '.openwave-patched'
    include = set(arguments.include)
    value = fingerprint(source, arguments.patch, arguments.strip, include, arguments.autoreconf)
    if marker.is_file() and marker.read_text().strip() == value:
        write_stamp(arguments.stamp, value + '\n')
        return
    shutil.rmtree(destination, ignore_errors=True)
    destination.mkdir(parents=True)
    for entry in selected(source, include):
        target = destination / entry.name
        if entry.is_dir() and not entry.is_symlink():
            shutil.copytree(entry, target, symlinks=True, ignore=shutil.ignore_patterns('.git'))
        else:
            shutil.copy2(entry, target, follow_symlinks=False)
    base = ['patch', f'-p{arguments.strip}', '-d', str(destination), '--no-backup-if-mismatch', '-s']

    def run_patch(extra, patch):
        return subprocess.run(base + extra + ['-i', patch], stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True)

    for patch in reversed(arguments.patch):
        if run_patch(['-R', '--dry-run'], patch).returncode == 0:
            reverted = run_patch(['-R'], patch)
            if reverted.returncode:
                sys.stderr.write(reverted.stdout)
                raise SystemExit(f'could not undo already applied patch: {patch}')
    for patch in arguments.patch:
        result = run_patch([], patch)
        if result.returncode:
            sys.stderr.write(result.stdout)
            raise SystemExit(f'patch failed: {patch}')
    if arguments.autoreconf:
        result = subprocess.run(['autoreconf', '-fi', arguments.autoreconf], cwd=destination, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
        if result.returncode:
            sys.stderr.write(result.stdout)
            raise SystemExit(f'autoreconf failed in {destination / arguments.autoreconf}')
    marker.write_text(value + '\n')
    write_stamp(arguments.stamp, value + '\n')
    print(f'patched {len(arguments.patch)} patch(es) into {destination.name}')


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    fetch_parser = commands.add_parser('fetch')
    fetch_parser.add_argument('--url', required=True)
    fetch_parser.add_argument('--sha256', required=True)
    fetch_parser.add_argument('--archive-dir', required=True)
    fetch_parser.add_argument('--destination', required=True)
    fetch_parser.add_argument('--strip', type=int, default=1)
    fetch_parser.add_argument('--stamp', required=True)
    patch_parser = commands.add_parser('patch')
    patch_parser.add_argument('--source', required=True)
    patch_parser.add_argument('--destination', required=True)
    patch_parser.add_argument('--patch', action='append', default=[])
    patch_parser.add_argument('--include', action='append', default=[])
    patch_parser.add_argument('--strip', type=int, default=1)
    patch_parser.add_argument('--stamp', required=True)
    patch_parser.add_argument('--autoreconf', default='')
    arguments = parser.parse_args()
    {'fetch': fetch, 'patch': apply_patches}[arguments.command](arguments)


if __name__ == '__main__':
    main()
