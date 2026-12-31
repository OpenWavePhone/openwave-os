#!/usr/bin/env python3
"""Rebuild the small early-boot binaries and policy into runtime staging.

Requires an already assembled runtime and the target SDK. Compilation
never uses rootfs as a sysroot. Failed builds are not installed.
"""
import argparse
import importlib.util
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from openwave_runtime_loader import MACHINES, architecture, library_aliases, verify_core_loader
from openwave_graphics_runtime import verify_mesa_runtime


def guest_path(root, path):
    pending = path.lstrip('/').split('/')
    parts = []
    links = 0
    while pending:
        part = pending.pop(0)
        if part in ('', '.'):
            continue
        if part == '..':
            if parts:
                parts.pop()
            continue
        candidate = root.joinpath(*parts, part)
        if candidate.is_symlink():
            links += 1
            if links > 40:
                raise RuntimeError(f'Guest symlink loop: {path}')
            target = os.readlink(candidate)
            if target.startswith('/'):
                parts = []
            pending = target.split('/') + pending
        else:
            parts.append(part)
    return root.joinpath(*parts)


def validate(root, target):
    arch = architecture(target)
    for name in ('bin/busybox', 'bin/sh', 'usr/bin/mount', 'usr/bin/umount'):
        path = guest_path(root, name)
        if not path.is_file() or not os.access(path, os.X_OK):
            raise RuntimeError(f'Missing target prerequisite: /{name}')
        with path.open('rb') as stream:
            header = stream.read(20)
        if header[:6] != b'\x7fELF\x02\x01' or header[18:20] != MACHINES[arch]:
            raise RuntimeError(f'Expected an {arch} target ELF: /{name}')


def runtime_root(path):
    if path.is_symlink():
        raise RuntimeError(f'Refusing symlinked runtime root: {path}')
    root = path.resolve(strict=True)
    if not root.is_dir():
        raise RuntimeError(f'Runtime root is not a directory: {root}')
    return root


def require_directory_path(root, relative):
    current = root
    for component in Path(relative).parts:
        current /= component
        if current.is_symlink():
            raise RuntimeError(f'Unsafe directory symlink: {current}')
        if current.exists() and not current.is_dir():
            raise RuntimeError(f'Expected runtime directory: {current}')


ACCOUNT_DIRECTORY = 'var/lib/openwave-accounts'
PASSWD_LINK = '../var/lib/openwave-accounts/passwd'


def read_account_file(path):
    descriptor = os.open(path, os.O_RDONLY | os.O_CLOEXEC | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(descriptor, 'rb') as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 \
                or info.st_mode & 0o7133 or info.st_uid not in (0, os.getuid()) \
                or info.st_gid not in (0, os.getgid()):
            raise RuntimeError(f'Unsafe account file: {path}')
        contents = stream.read(1048577)
        if len(contents) > 1048576 or b'\0' in contents:
            raise RuntimeError(f'Invalid account database: {path}')
        return contents


def account_layout_plan(root):
    """Validate both sides before creating directories or replacing passwd."""
    require_directory_path(root, 'etc')
    require_directory_path(root, ACCOUNT_DIRECTORY)
    directory = root / ACCOUNT_DIRECTORY
    if directory.exists():
        info = directory.stat()
        if info.st_uid not in (0, os.getuid()) or info.st_gid not in (0, os.getgid()) \
                or info.st_mode & 0o7022:
            raise RuntimeError(f'Wrong owner or permissions on the account directory: {directory}')
    passwd, backing = root / 'etc/passwd', directory / 'passwd'
    backing_bytes = None
    if backing.is_symlink():
        raise RuntimeError(f'Refusing symlinked account backing: {backing}')
    if backing.exists():
        backing_bytes = read_account_file(backing)
    if passwd.is_symlink():
        if os.readlink(passwd) != PASSWD_LINK:
            raise RuntimeError(f'Unexpected passwd symlink: {passwd}')
        if backing_bytes is None:
            raise RuntimeError('Passwd symlink has no account backing')
        return backing_bytes
    if passwd.exists():
        source_bytes = read_account_file(passwd)
        if backing_bytes is not None and backing_bytes != source_bytes:
            raise RuntimeError('Conflicting passwd and account backing; refusing to replace either')
        return source_bytes
    if backing_bytes is None:
        raise RuntimeError('Missing passwd database; stage target accounts first')
    return backing_bytes


def migrate_accounts(root, contents):
    directory = root / ACCOUNT_DIRECTORY
    backing, passwd = directory / 'passwd', root / 'etc/passwd'
    if not backing.exists():
        descriptor, temporary_name = tempfile.mkstemp(prefix='.passwd-', dir=directory)
        temporary = Path(temporary_name)
        try:
            with os.fdopen(descriptor, 'wb') as stream:
                stream.write(contents)
                stream.flush()
                os.fchmod(stream.fileno(), 0o644)
                os.fsync(stream.fileno())
            os.link(temporary, backing, follow_symlinks=False)
        finally:
            temporary.unlink()
    if backing.is_symlink() or read_account_file(backing) != contents:
        raise RuntimeError('Account backing changed during migration')
    backing.chmod(0o644)
    if passwd.is_symlink():
        if os.readlink(passwd) != PASSWD_LINK:
            raise RuntimeError('Passwd link changed during migration')
        return
    if not passwd.exists():
        passwd.symlink_to(PASSWD_LINK)
        return
    if read_account_file(passwd) != contents:
        raise RuntimeError('Passwd changed during migration; original preserved')
    temporary = passwd.with_name('.passwd-link-' + uuid.uuid4().hex)
    temporary.symlink_to(PASSWD_LINK)
    try:
        temporary.replace(passwd)
    finally:
        temporary.unlink(missing_ok=True)


def prepare_layout(root):
    root = runtime_root(root)
    for relative in ('var/log', 'var/lib/misc',
                     'var/openwave/wallpaper', ACCOUNT_DIRECTORY, 'etc'):
        require_directory_path(root, relative)
    accounts = account_layout_plan(root)
    links = (('var/run', '/run'), ('var/lock', '/run/lock'),
             ('etc/mtab', '/proc/self/mounts'),
             ('etc/resolv.conf', '/run/NetworkManager/resolv.conf'))
    for relative, target in links:
        destination = root / relative
        if destination.is_symlink():
            if os.readlink(destination) != target:
                raise RuntimeError(f'Unexpected guest symlink: {relative}')
        elif destination.exists():
            if not destination.is_dir() or any(destination.iterdir()):
                raise RuntimeError(f'Refusing to replace {relative}')
    for relative in ('var/log', 'var/lib/misc',
                     'var/openwave', 'var/openwave/wallpaper', ACCOUNT_DIRECTORY):
        destination = root / relative
        if guest_path(root, relative) != destination:
            raise RuntimeError(f'Unsafe directory: {relative}')
        destination.mkdir(parents=True, exist_ok=True)
        destination.chmod(0o755)
    for relative, target in links:
        destination = root / relative
        if destination.is_symlink():
            if os.readlink(destination) != target:
                raise RuntimeError(f'Unexpected guest symlink: {relative}')
        else:
            if destination.is_dir():
                destination.rmdir()
            elif destination.exists():
                raise RuntimeError(f'Refusing to replace {relative}')
            destination.symlink_to(target)
    migrate_accounts(root, accounts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rootfs', type=Path, required=True)
    parser.add_argument('--sdk', type=Path, default=Path(os.environ.get('OPENWAVE_SDK') or ROOT / 'toolchain'))
    parser.add_argument('--target', default='x86_64-unknown-openwave')
    args = parser.parse_args()
    root, sdk = runtime_root(args.rootfs), args.sdk.resolve(strict=True)
    validate(root, args.target)
    verify_mesa_runtime(root)
    prepare_layout(root)
    output = Path(os.environ.get('OPENWAVE_BOOT_BUILD', ROOT / 'out/boot-build')) / args.target
    output.mkdir(parents=True, exist_ok=True)
    sysroot = sdk / 'sysroot' / args.target
    if not sysroot.is_dir() and os.environ.get('OPENWAVE_SYSTEMD_SYSROOT'):
        sysroot = Path(os.environ['OPENWAVE_SYSTEMD_SYSROOT']).resolve(strict=True)
    common = [str(sdk / 'bin/clang'), '--target=' + args.target,
              '--sysroot=' + str(sysroot),
              '-O2', '-Wall', '-Wextra', '-Werror',
              '-I' + str(ROOT / 'userspace/security/selinux')]
    subprocess.run(common + [str(ROOT / 'userspace/boot/runtime-check.c'), '-lselinux',
                             '-o', str(output / 'openwave-runtime-check')], check=True)
    stage = [sys.executable, str(ROOT / 'scripts/stage-systemd-rootfs.py'), '--rootfs', str(root)]
    userspace = Path(os.environ.get('OPENWAVE_RUNTIME_STAGE', ROOT / 'out/staging' / args.target / 'userspace'))
    if (userspace / 'System/Services').is_dir():
        stage += ['--daemons-stage', str(userspace)]
    for option, variable in (('--stage', 'OPENWAVE_SYSTEMD_STAGE'), ('--dbus-stage', 'OPENWAVE_DBUS_STAGE'),
                             ('--sysroot', 'OPENWAVE_SYSTEMD_SYSROOT')):
        if os.environ.get(variable):
            stage += [option, os.environ[variable]]
    packages = Path(os.environ.get('OPENWAVE_RPM_DIR', ROOT / 'out/rpms' / args.target))
    if not any(packages.glob('openwave-*.rpm')):
        raise SystemExit(f'No OpenWave system packages in {packages}; run scripts/build-rpms.py')
    stage += ['--rpms', str(packages)]
    subprocess.run(stage, check=True)
    subprocess.run(['python3', str(ROOT / 'scripts/build-openwave-selinux.py'),
                    '--sdk', str(sdk), '--target', args.target,
                    '--stage', str(output / 'stage'), '--output', str(output / 'policy')], check=True)
    for source, relative in (
            (output / 'openwave-runtime-check', 'System/Services/openwave-runtime-check'),
            (ROOT / 'config/display/kms.json', 'etc/openwave/kms.json'),
            (ROOT / 'config/network/NetworkManager.conf', 'etc/NetworkManager/NetworkManager.conf'),
            (ROOT / 'config/waydroid/zz-openwave-waydroid.conf',
             'etc/dbus-1/system.d/zz-openwave-waydroid.conf'),
            (ROOT / 'config/waydroid/20-waydroid-unmanaged.conf',
             'etc/NetworkManager/conf.d/20-waydroid-unmanaged.conf'),
            (ROOT / 'config/udev/70-openwave-drm.rules',
             'etc/udev/rules.d/70-openwave-drm.rules'),
            (ROOT / 'config/udev/70-openwave-sound.rules',
             'etc/udev/rules.d/70-openwave-sound.rules'),
            (ROOT / 'config/udev/70-openwave-input.rules',
             'etc/udev/rules.d/70-openwave-input.rules'),
            (ROOT / 'config/udev/70-openwave-diagnostics.rules',
             'etc/udev/rules.d/70-openwave-diagnostics.rules'),
            (ROOT / 'config/udev/71-openwave-power-key.rules',
             'etc/udev/rules.d/71-openwave-power-key.rules'),
            (root / 'usr/bin/busybox', 'usr/share/openwave/diagshell/bin/busybox')):
        destination = root / relative
        if guest_path(root, relative) != destination or destination.is_symlink():
            raise RuntimeError(f'Refusing symlinked boot destination: {destination}')
        destination.parent.mkdir(parents=True, exist_ok=True)
        temporary = destination.with_name(destination.name + '.new')
        with temporary.open('xb') as stream:
            stream.write(source.read_bytes())
        temporary.chmod(0o644 if relative.endswith(('.rules', '.json', '.conf', '.apk')) else 0o755)
        temporary.replace(destination)
    spec = importlib.util.spec_from_file_location('policy', ROOT / 'scripts/build-openwave-selinux.py')
    policy = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(policy)
    policy.prepare_stage_etc(root)
    shutil.copytree(output / 'stage/etc/selinux', root / 'etc/selinux', dirs_exist_ok=True)
    policy.prune_stale_policies(root / 'etc/selinux/openwave/policy')
    policy.verify(root, args.target)
    aliases = library_aliases(root, args.target)
    count = verify_core_loader(root, args.target)
    print(f'Loader defaults: {len(aliases)} aliases added; {count} core ELF programs checked')


if __name__ == '__main__':
    main()
