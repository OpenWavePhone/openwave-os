#!/usr/bin/env python3
import argparse
from pathlib import Path
import re

APPARMOR = re.compile(rb'^\s*lxc\.(?:aa_profile|apparmor\.profile)\s*=.*(?:\n|$)', re.M)
ANDROID_CONTEXT = 'system_u:system_r:openwave_android_t:s0'
DEVICE_RULES = '/var/lib/waydroid/openwave-devices.conf'
SELINUX = (b'\n# OpenWave: confine the Android payload separately from the LXC monitor.\n'
           b'lxc.selinux.context = ' + ANDROID_CONTEXT.encode() + b'\n'
           b'lxc.cgroup2.devices.deny = a\n'
           b'lxc.cgroup2.devices.allow = c 1:3 rwm\n'
           b'lxc.cgroup2.devices.allow = c 1:5 rwm\n'
           b'lxc.cgroup2.devices.allow = c 1:7 rwm\n'
           b'lxc.cgroup2.devices.allow = c 1:8 rwm\n'
           b'lxc.cgroup2.devices.allow = c 1:9 rwm\n'
           b'lxc.cgroup2.devices.allow = c 1:11 wm\n'
           b'lxc.cgroup2.devices.allow = c 5:0 rwm\n'
           b'lxc.cgroup2.devices.allow = c 5:1 rwm\n'
           b'lxc.cgroup2.devices.allow = c 5:2 rwm\n'
           b'lxc.cgroup2.devices.allow = c 136:* rwm\n'
           b'lxc.cgroup2.devices.allow = c 10:183 rwm\n'
           b'lxc.cgroup2.devices.allow = c 10:200 rwm\n'
           b'lxc.cgroup2.devices.allow = c 10:223 rwm\n'
           b'lxc.cgroup2.devices.allow = c 10:229 rwm\n'
           b'lxc.cgroup2.devices.allow = c 10:237 rwm\n'
           b'lxc.cgroup2.devices.allow = c 10:239 rwm\n'
           b'lxc.cgroup2.devices.allow = b 7:* rwm\n'
           b'lxc.cgroup2.devices.allow = c 226:128 rwm\n'
           b'lxc.include = ' + DEVICE_RULES.encode() + b'\n')
TEMPLATES = ('config_1', 'config_3')


def transform(name, content):
    updated = APPARMOR.sub(b'', content)
    if name == 'config_3' and not updated.endswith(SELINUX):
        if b'lxc.selinux.context' in updated:
            raise RuntimeError('Unexpected SELinux context in LXC template')
        updated = updated.rstrip(b'\n') + b'\n' + SELINUX
    return updated


def prepare(package, prefix='usr'):
    for name in TEMPLATES:
        path = package / prefix / 'lib/waydroid/data/configs' / name
        if path.is_symlink() or not path.is_file():
            raise RuntimeError(f'Missing or symlinked LXC template: {path}')
        content = path.read_bytes()
        updated = transform(name, content)
        if content != updated:
            path.write_bytes(updated)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Apply OpenWave adjustments to generated LXC templates')
    parser.add_argument('--package', type=Path, required=True)
    parser.add_argument('--prefix', default='usr')
    arguments = parser.parse_args()
    prepare(arguments.package, arguments.prefix.strip('/'))
