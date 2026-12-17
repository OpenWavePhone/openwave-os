import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VERSION = '1.13.2'
URL = 'https://github.com/ninja-build/ninja/archive/refs/tags/v%s.tar.gz' % VERSION
SHA256 = '974d6b2f4eeefa25625d34da3cb36bdcebe7fbce40f4c16ac0835fd1c0cbae17'
PATCH = ROOT / 'patches' / 'ninja' / '0001-frontend-file.patch'
OUT = ROOT / 'out' / 'frontend'


def digest(path):
    h = hashlib.sha256()
    with open(path, 'rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def fetch(tarball):
    tarball.parent.mkdir(parents=True, exist_ok=True)
    partial = tarball.with_suffix('.part')
    with urllib.request.urlopen(URL, timeout=60) as response, open(partial, 'wb') as out:
        shutil.copyfileobj(response, out)
    if digest(partial) != SHA256:
        partial.unlink()
        raise SystemExit('ninja source tarball does not match the pinned sha256')
    partial.replace(tarball)


def supports_frontend(binary):
    try:
        result = subprocess.run([str(binary), '--help'], capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return False
    return 'frontend_file' in (result.stdout + result.stderr)


def build(args):
    out = Path(args.out)
    tarball = out / 'downloads' / ('ninja-%s.tar.gz' % VERSION)
    source = out / 'ninja-src'
    binary = out / 'bin' / 'ninja'
    if supports_frontend(binary) and not args.force:
        print('ninja with --frontend_file already built: %s' % binary)
        return 0
    if not tarball.exists():
        if not args.fetch:
            print('ninja %s source is not present; run with --fetch to download it from\n  %s' % (VERSION, URL), file=sys.stderr)
            return 2
        fetch(tarball)
    if digest(tarball) != SHA256:
        print('ninja source tarball does not match the pinned sha256', file=sys.stderr)
        return 2
    if source.exists():
        shutil.rmtree(source)
    source.mkdir(parents=True)
    with tarfile.open(tarball) as archive:
        archive.extractall(source, filter='data')
    tree = next(source.iterdir())
    subprocess.run(['patch', '-p1', '-i', str(PATCH)], cwd=tree, check=True)
    subprocess.run([sys.executable, 'configure.py', '--bootstrap'], cwd=tree, check=True,
                   env=dict(os.environ, CXXFLAGS=os.environ.get('CXXFLAGS', '-O2')))
    binary.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(tree / 'ninja', binary)
    if not supports_frontend(binary):
        print('built ninja does not report --frontend_file', file=sys.stderr)
        return 1
    print('built %s' % binary)
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description='Build the Ninja that writes the OpenWave frontend stream.')
    parser.add_argument('--out', default=str(OUT))
    parser.add_argument('--fetch', action='store_true')
    parser.add_argument('--force', action='store_true')
    return build(parser.parse_args(argv))


if __name__ == '__main__':
    sys.exit(main())
