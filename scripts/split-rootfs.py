#!/usr/bin/env python3
"""Split a prepared OpenWave rootfs into a system tree and a userdata tree.

The system tree keeps empty mount points for /Data, /Applications, /var and /opt.
The userdata tree is what the userdata image holds, mounted directly at /Data:

    Applications/           -> bind-mounted onto /Applications
    Services/system/        administrator-installed system services
    SystemData/var/         -> bind-mounted onto /var
    SystemData/opt/         -> bind-mounted onto /opt (files of system packages)
    Users/<USER>/           home directories

Neither tree is built in place: files of the system tree are hard links to the
rootfs, the small userdata tree is copied. The rootfs is never modified.
"""
import argparse
import errno
import os
from pathlib import Path
import shutil
import stat
import sys

DATA_ROOTS = ('Data', 'Applications', 'var', 'opt')
MOUNT_POINTS = ('usr/local/lib/systemd/system',)


def refuse(message):
    raise RuntimeError(message)


def clone_directory(source, target):
    target.mkdir()
    shutil.copystat(source, target, follow_symlinks=False)


def link_file(source, target):
    """Hard-link SOURCE to TARGET, or copy it when they are on different disks."""
    try:
        os.link(source, target)
    except OSError as error:
        if error.errno != errno.EXDEV:
            raise
        shutil.copy2(source, target, follow_symlinks=False)


def clone_tree(source, target, copy_files):
    """Recreate SOURCE below TARGET, hard-linking files unless COPY_FILES."""
    clone_directory(source, target)
    with os.scandir(source) as scan:
        entries = sorted(scan, key=lambda entry: entry.name)
    for entry in entries:
        name = entry.name
        source_path = Path(entry.path)
        target_path = target / name
        mode = entry.stat(follow_symlinks=False).st_mode
        if stat.S_ISDIR(mode):
            clone_tree(source_path, target_path, copy_files)
        elif stat.S_ISLNK(mode):
            os.symlink(os.readlink(source_path), target_path)
        elif stat.S_ISREG(mode):
            if copy_files:
                shutil.copy2(source_path, target_path, follow_symlinks=False)
            else:
                link_file(source_path, target_path)
        else:
            refuse(f'Unsupported file type in rootfs: {source_path}')


def build_system_tree(rootfs, system):
    clone_directory(rootfs, system)
    with os.scandir(rootfs) as scan:
        entries = sorted(scan, key=lambda entry: entry.name)
    for entry in entries:
        name = entry.name
        source_path = Path(entry.path)
        target_path = system / name
        mode = entry.stat(follow_symlinks=False).st_mode
        if name in DATA_ROOTS:
            if not stat.S_ISDIR(mode):
                refuse(f'/{name} must be a directory in the rootfs')
            clone_directory(source_path, target_path)
        elif stat.S_ISDIR(mode):
            clone_tree(source_path, target_path, copy_files=False)
        elif stat.S_ISLNK(mode):
            os.symlink(os.readlink(source_path), target_path)
        elif stat.S_ISREG(mode):
            link_file(source_path, target_path)
        else:
            refuse(f'Unsupported file type in rootfs: {source_path}')
    for relative in MOUNT_POINTS:
        path = system / relative
        for parent in reversed(Path(relative).parents):
            if parent != Path('.') and not (system / parent).exists():
                (system / parent).mkdir(mode=0o755)
        if not path.exists():
            path.mkdir(mode=0o755)


def build_data_tree(rootfs, data):
    # /Data itself.
    clone_tree(rootfs / 'Data', data, copy_files=True)
    # /Applications and /var move below it.
    (data / 'SystemData').mkdir(mode=0o755)
    clone_tree(rootfs / 'Applications', data / 'Applications', copy_files=True)
    clone_tree(rootfs / 'var', data / 'SystemData/var', copy_files=True)
    clone_tree(rootfs / 'opt', data / 'SystemData/opt', copy_files=True)
    services = data / 'Services'
    services.mkdir(mode=0o755, exist_ok=True)
    (services / 'system').mkdir(mode=0o755, exist_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('rootfs', type=Path)
    parser.add_argument('system_tree', type=Path)
    parser.add_argument('data_tree', type=Path)
    args = parser.parse_args()
    if args.rootfs.is_symlink():
        refuse(f'Refusing symlinked rootfs: {args.rootfs}')
    rootfs = args.rootfs.resolve(strict=True)
    if not rootfs.is_dir():
        refuse(f'Not a directory: {rootfs}')
    for destination in (args.system_tree, args.data_tree):
        if destination.exists() or destination.is_symlink():
            refuse(f'Refusing to reuse an existing path: {destination}')
        destination.parent.mkdir(parents=True, exist_ok=True)
    build_system_tree(rootfs, args.system_tree)
    build_data_tree(rootfs, args.data_tree)
    print(f'Split done: system files in {args.system_tree}, user data in {args.data_tree}')
    return 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (RuntimeError, OSError) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        raise SystemExit(1)
