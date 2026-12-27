#!/usr/bin/env python3
"""Install the OpenWave system packages into an offline root filesystem.

Used by image composition: the target root is never booted and nothing is
started. The RPM database is written inside the root at the OpenWave system
database path (%_ow_dbpath), so it is replaced together with the system image.
Scriptlets are skipped; vendor enablement ships as symlinks inside the packages.

    scripts/install-rpms.py --root rootfs --rpms out/rpms/x86_64-unknown-openwave
"""
import argparse
import os
import platform
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package_registry

ROOT = Path(__file__).resolve().parents[1]
DBPATH = '/usr/lib/sysimage/rpm'


def tools(host):
    environment = dict(os.environ)
    if host:
        library = host / f'usr/lib/{platform.machine()}-linux-gnu'
        environment.update(PATH=f'{host}/usr/bin:' + environment['PATH'],
                           LD_LIBRARY_PATH=f'{library}:' + environment.get('LD_LIBRARY_PATH', ''),
                           RPM_CONFIGDIR=str(host / 'usr/lib/rpm'))
    return environment


def remove_legacy(root, registry, names):
    """Delete files that an earlier layout installed outside RPM and a package now owns."""
    for name in names:
        for relative in registry['packages'].get(name, {}).get('replaces_paths', []):
            path = root / relative
            if path.is_symlink() or path.is_file():
                path.unlink()
                print(f'removed legacy {relative}')
            elif path.is_dir() and not any(path.iterdir()):
                path.rmdir()
                print(f'removed legacy directory {relative}')


def apply_presets(root, names, host):
    """Enable what the installed packages' presets enable. Nothing is started: the root is offline."""
    scopes = {'system': ('/usr/lib/systemd/system-preset/', []), 'user': ('/usr/lib/systemd/user-preset/', [])}
    for name in names:
        listing = subprocess.run(['unshare', '-Ur', 'rpm', '--root', str(root), '--dbpath', DBPATH, '-ql', name],
                                 check=True, capture_output=True, text=True, env=tools(host)).stdout.split()
        for path in listing:
            for directory, units in scopes.values():
                if path.startswith(directory) and path.endswith('.preset'):
                    for line in (root / path.lstrip('/')).read_text().splitlines():
                        fields = line.split()
                        if len(fields) == 2 and fields[0] == 'enable':
                            units.append(fields[1])
    if scopes['system'][1]:
        subprocess.run(['systemctl', f'--root={root}', 'preset', *scopes['system'][1]], check=True)
    if scopes['user'][1]:
        subprocess.run(['systemctl', f'--root={root}', '--global', 'preset', *scopes['user'][1]], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--rpms', type=Path, required=True)
    parser.add_argument('--host-rpm', type=Path, default=os.environ.get('OPENWAVE_HOST_RPM'))
    parser.add_argument('packages', nargs='*', help='package names (default: every package in the registry)')
    args = parser.parse_args()
    root = args.root.resolve()
    if not root.is_dir():
        parser.error(f'No such root: {root}')
    registry = package_registry.load()
    # Packages marked "optional" in a registry are installed only when named, here or in
    # OPENWAVE_OPTIONAL_PACKAGES (colon separated).
    optional = [name for name in os.environ.get('OPENWAVE_OPTIONAL_PACKAGES', '').split(':') if name]
    names = args.packages or [name for name, entry in registry['packages'].items()
                              if not entry.get('optional') or name in optional]
    files = []
    for name in names:
        found = sorted(args.rpms.glob(f'{name}-[0-9]*.rpm'))
        if not found:
            sys.exit(f'No RPM for {name} in {args.rpms}; run scripts/build-rpms.py')
        files.append(found[-1])
    host = args.host_rpm or ROOT / 'out/appdeploy-test/host-rpm'
    host = Path(host).resolve() if Path(host).exists() else None
    if host is None and not shutil.which('rpm'):
        sys.exit('rpm not found; set OPENWAVE_HOST_RPM to a directory with usr/bin/rpm')
    remove_legacy(root, registry, names)
    # A user namespace makes the root-owned payload installable without root; the
    # image builders apply final ownership (scripts/image-owners.py).
    command = ['unshare', '-Ur', 'rpm', '--root', str(root), '--dbpath', DBPATH,
               '-U', '--replacepkgs', '--noscripts', '--nosignature'] + [str(path) for path in files]
    print('+', ' '.join(command), flush=True)
    subprocess.run(command, check=True, env=tools(host))
    apply_presets(root, names, host)


if __name__ == '__main__':
    main()
