#!/usr/bin/env python3
"""Static validation of a staged OpenWave systemd runtime root (read-only)."""
import argparse
import importlib.util
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REQUIRED_UNITS = ('dbus.socket', 'systemd-journald.service', 'systemd-logind.service', 'systemd-udevd.service',
                  'openwave-selinux-enforcing.service', 'openwave-identityd.socket', 'com.openwave.appd.service',
                  'com.openwave.permissiond.service', 'powerd.service', 'connectivityd.service', 'timed.service',
                  'loggerd.service', 'audiod.service', 'openwave-ocean.service', 'NetworkManager.service')
REQUIRED_USER_UNITS = ('com.openwave.promptd.service', 'wallpaperagentd.service', 'openwave-portal.service')
EXEC_KEYS = ('ExecStart', 'ExecStartPre', 'ExecStartPost', 'ExecStop', 'ExecStopPost', 'ExecReload')


def load_stage_module():
    spec = importlib.util.spec_from_file_location('stage', ROOT / 'scripts/stage-systemd-rootfs.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def resolve(root, path):
    current = root
    pending = path.lstrip('/').split('/')
    links = 0
    while pending:
        part = pending.pop(0)
        if part in ('', '.'):
            continue
        if part == '..':
            current = current.parent if current != root else root
            continue
        current = current / part
        if current.is_symlink():
            links += 1
            if links > 40:
                return None
            target = os.readlink(current)
            current = current.parent
            if target.startswith('/'):
                current = root
            pending = target.split('/') + pending
    return current


def exec_paths(text):
    for line in text.splitlines():
        key, _, value = line.partition('=')
        if key not in EXEC_KEYS:
            continue
        value = value.strip().lstrip('-@+!:')
        if value.startswith('/'):
            yield value.split()[0]


def owned_units():
    names = {path.name for path in (ROOT / 'userspace').rglob('*.service')}
    names |= {path.name for path in (ROOT / 'OceanLauncher').glob('*/*.service')}
    return names


def validate(root):
    problems = []
    stage = load_stage_module()
    init = root / 'sbin/init'
    if not init.is_symlink() or os.readlink(init) != '../usr/lib/systemd/systemd':
        problems.append('/sbin/init is not the systemd link')
    elif not (root / 'usr/lib/systemd/systemd').is_file():
        problems.append('/usr/lib/systemd/systemd is missing')
    for relative in stage.OPENRC_PATHS:
        if relative == 'init':
            continue
        if (root / relative).exists() or (root / relative).is_symlink():
            problems.append(f'OpenRC leftover: /{relative}')
    legacy = root / 'init'
    if legacy.exists() and not (legacy.is_symlink() and os.readlink(legacy) == 'sbin/init'):
        problems.append('/init is not the compatibility link to /sbin/init')
    system = root / 'usr/lib/systemd/system'
    user = root / 'usr/lib/systemd/user'
    for name in REQUIRED_UNITS:
        if not (system / name).exists():
            problems.append(f'missing system unit {name}')
    for name in REQUIRED_USER_UNITS:
        if not (user / name).exists():
            problems.append(f'missing user unit {name}')
    for scope in (system, user):
        for link in scope.rglob('*'):
            if link.is_symlink() and link.parent.name.endswith(('.wants', '.requires')):
                if os.readlink(link) != '/dev/null' and not link.resolve().exists():
                    problems.append(f'dangling unit link {link.relative_to(root)}')
    if not (system / 'sysinit.target.d/10-openwave-security.conf').is_file():
        problems.append('sysinit.target is not wired to the SELinux enforcing check')
    wanted = owned_units()
    for scope in (system, user):
        for unit in sorted(scope.glob('*.service')):
            if unit.name not in wanted:
                continue
            text = unit.read_text()
            if re.search(r'rc-service|rc-update|openrc|/etc/init\.d', text):
                problems.append(f'{unit.name} still refers to OpenRC')
            directory = re.search(r'^RootDirectory=(/\S+)$', text, re.MULTILINE)
            service_root = resolve(root, directory[1]) if directory else root
            for path in exec_paths(text):
                if path.startswith('/Applications/'):
                    continue
                target = service_root and resolve(service_root, path)
                if target is None or not target.exists():
                    problems.append(f'{unit.name}: missing executable {path}')
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('rootfs', type=Path)
    args = parser.parse_args()
    problems = validate(args.rootfs.resolve(strict=True))
    for problem in problems:
        print(f'FAIL {problem}', file=sys.stderr)
    print(f'systemd rootfs validation: {len(problems)} problem(s)')
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
