#!/usr/bin/env python3
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_TRIPLE = 'x86_64-unknown-openwave'
DEFAULT_STAGE = ROOT / 'out/sdk-dependencies' / DEFAULT_TRIPLE / 'systemd-openwave/stage'
UNITS = ROOT / 'userspace/systemd'
DEFAULT_DBUS_STAGE = ROOT / 'out/sdk-dependencies' / DEFAULT_TRIPLE / 'systemd-openwave/dbus-stage'
DBUS_PATHS = ('usr/lib64/libdbus-1.so.3.38.3', 'usr/bin/dbus-daemon', 'usr/bin/dbus-send', 'usr/bin/dbus-monitor', 'usr/bin/dbus-run-session',
              'usr/bin/dbus-update-activation-environment', 'usr/bin/dbus-uuidgen', 'usr/lib/tmpfiles.d/dbus.conf',
              'usr/lib/systemd/system/dbus.service', 'usr/lib/systemd/system/dbus.socket',
              'usr/lib/systemd/system/multi-user.target.wants/dbus.service',
              'usr/lib/systemd/system/sockets.target.wants/dbus.socket',
              'usr/lib/systemd/user/dbus.service', 'usr/lib/systemd/user/dbus.socket',
              'usr/lib/systemd/user/sockets.target.wants/dbus.socket')
RUNTIME_LIBRARIES = ('libopenwave-identity.so*', 'libopenwave-prompts.so*', 'libopenwave-filechooser.so*',
                     'libseccomp.so.2*', 'libpam.so.0*', 'libpam_misc.so.0*', 'libpamc.so.0*',
                     'libcrypt.so.1*', 'libpcre2-8.so.0*')
SKIP_PREFIXES = ('usr/include', 'usr/share/doc', 'usr/share/bash-completion', 'usr/share/zsh',
                 'usr/share/polkit-1', 'usr/lib64/pkgconfig', 'usr/share/pkgconfig', 'usr/lib64/cmake')
SKIP_SUFFIXES = ('.a', '.la', '.pc')
DROP = ('usr/lib/tmpfiles.d/home.conf', 'usr/lib/tmpfiles.d/x11.conf', 'usr/lib/tmpfiles.d/legacy.conf',
        'usr/lib/tmpfiles.d/provision.conf', 'usr/lib/tmpfiles.d/root.conf',
        'usr/lib/tmpfiles.d/20-systemd-ssh-generator.conf', 'usr/lib/tmpfiles.d/20-systemd-osc-context.conf',
        'usr/lib/tmpfiles.d/20-systemd-shell-extra.conf', 'usr/lib/tmpfiles.d/etc.conf',
        'usr/lib/sysctl.d/50-default.conf', 'usr/lib/sysctl.d/50-pid-max.conf', 'usr/lib/sysctl.d/50-coredump.conf',
        'usr/lib/tmpfiles.d/credstore.conf', 'usr/lib/tmpfiles.d/20-systemd-userdb.conf',
        'usr/lib/systemd/system-generators/systemd-gpt-auto-generator',
        'usr/lib/systemd/system-generators/systemd-ssh-generator',
        'usr/lib/systemd/system-generators/systemd-getty-generator',
        'usr/lib/systemd/system-generators/systemd-clonesetup-generator',
        'upstream-units.json', 'etc/profile.d', 'etc/ssh', 'etc/X11', 'etc/credstore', 'etc/credstore.encrypted')
GROUPS = (('adm', 4), ('tty', 5), ('disk', 6), ('lp', 7), ('kmem', 9), ('cdrom', 11), ('dialout', 18),
          ('tape', 26), ('clock', 33), ('kvm', 36), ('utmp', 43), ('sgx', 106), ('users', 107),
          ('empower', 108), ('systemd-journal', 109))


class StageError(Exception):
    pass


def skipped(relative):
    text = relative.as_posix()
    return text.startswith(SKIP_PREFIXES) or text.endswith(SKIP_SUFFIXES) or text in DROP or text.startswith(tuple(item + '/' for item in DROP))


def place(source, destination):
    if destination.is_symlink() or destination.is_file():
        destination.unlink()
    elif destination.is_dir():
        raise StageError(f'refusing to replace directory {destination} with {source}')
    destination.parent.mkdir(parents=True, exist_ok=True)
    if source.is_symlink():
        os.symlink(os.readlink(source), destination)
    else:
        shutil.copy2(source, destination)


def merge(source_root, rootfs, count):
    for current, directories, files in os.walk(source_root):
        base = Path(current)
        relative = base.relative_to(source_root)
        if skipped(relative):
            directories[:] = []
            continue
        target = rootfs / relative
        if target.is_symlink():
            raise StageError(f'refusing to write through symlinked directory {target}')
        target.mkdir(parents=True, exist_ok=True)
        for name in sorted(files) + [d for d in directories if (base / d).is_symlink()]:
            source = base / name
            if skipped(relative / name):
                continue
            place(source, target / name)
            count[0] += 1
        directories[:] = [d for d in directories if not (base / d).is_symlink()]


def runtime_libraries(sysroot, rootfs, count):
    library = sysroot / 'usr/lib64'
    names = set()
    for pattern in RUNTIME_LIBRARIES:
        names.update(path.name for path in library.glob(pattern))
    if not any(name.startswith('libseccomp.so.2') for name in names):
        raise StageError('libseccomp.so.2 is missing from the target sysroot')
    if not any(name.startswith('libpam.so.0') for name in names):
        raise StageError('libpam.so.0 is missing from the target sysroot')
    for name in sorted(names):
        place(library / name, rootfs / 'usr/lib64' / name)
        count[0] += 1
    modules = library / 'security'
    if not modules.is_dir():
        raise StageError('PAM modules are missing from the target sysroot')
    merge(modules, rootfs / 'usr/lib64/security', count)


def build_hwdb(stage, rootfs):
    library = stage / 'usr/lib64/systemd'
    tool = stage / 'usr/bin/systemd-hwdb'
    environment = dict(os.environ, LD_LIBRARY_PATH=str(library))
    result = subprocess.run([str(tool), '--root', str(rootfs), '--usr', 'update'], env=environment,
                            capture_output=True, text=True)
    if result.returncode:
        raise StageError('systemd-hwdb failed: ' + (result.stderr or result.stdout).strip())
    if not (rootfs / 'usr/lib/udev/hwdb.bin').is_file():
        raise StageError('systemd-hwdb produced no usr/lib/udev/hwdb.bin')


def ensure_groups(rootfs):
    path = rootfs / 'etc/group'
    if path.is_symlink() or not path.is_file():
        raise StageError('rootfs/etc/group must be a regular file')
    lines = path.read_text().splitlines()
    names = {line.split(':')[0] for line in lines}
    numbers = {line.split(':')[2] for line in lines if line.count(':') >= 3}
    for name, number in GROUPS:
        if name in names:
            continue
        if str(number) in numbers:
            raise StageError(f'group id {number} for {name} is already used')
        lines.append(f'{name}:x:{number}:')
    path.write_text('\n'.join(lines) + '\n')


def link_init(rootfs):
    sbin = rootfs / 'sbin'
    if sbin.is_symlink() or not sbin.is_dir():
        raise StageError('rootfs/sbin must be a real directory')
    link = sbin / 'init'
    if link.is_symlink() or link.exists():
        link.unlink()
    os.symlink('../usr/lib/systemd/systemd', link)
    compatibility = rootfs / 'init'
    if compatibility.is_symlink() or compatibility.exists():
        compatibility.unlink()
    os.symlink('sbin/init', compatibility)


def overlay_dbus(dbus_stage, rootfs, count):
    for relative in DBUS_PATHS:
        source = dbus_stage / relative
        if not (source.is_file() or source.is_symlink()):
            raise StageError(f'dbus stage lacks {relative}; build //:system_stage with ./build-openwave')
        place(source, rootfs / relative)
        count[0] += 1


def overlay_daemons(daemons_stage, rootfs, count):
    for source in sorted((daemons_stage / 'usr/libexec').glob('openwave-android-*')):
        place(source, rootfs / source.relative_to(daemons_stage))
        count[0] += 1
    services = daemons_stage / 'System/Services'
    if not services.is_dir():
        raise StageError('daemons stage lacks System/Services; run make -C userspace/daemons install')
    for source in sorted(services.iterdir()):
        place(source, rootfs / source.relative_to(daemons_stage))
        count[0] += 1
    for scope in ('system', 'user'):
        base = daemons_stage / 'usr/lib/systemd' / scope
        if not base.is_dir():
            continue
        for source in sorted(base.rglob('*')):
            if source.is_file() or source.is_symlink():
                place(source, rootfs / source.relative_to(daemons_stage))
                count[0] += 1
    for bus in ('usr/share/dbus-1/system.d', 'usr/share/dbus-1/services'):
        base = daemons_stage / bus
        for source in sorted(base.glob('org.openwave.*')) if base.is_dir() else ():
            place(source, rootfs / source.relative_to(daemons_stage))
            count[0] += 1
    for source in sorted((daemons_stage / 'usr/lib/tmpfiles.d').glob('openwave-*.conf')):
        place(source, rootfs / source.relative_to(daemons_stage))
        count[0] += 1
    shell = Path('usr/share/openwave/diagshell')  # the root folder of diagshell@.service, empty mount points included
    if (daemons_stage / shell).is_dir():
        merge(daemons_stage / shell, rootfs / shell, count)


OPENRC_PATHS = ('init', 'etc/init.d', 'etc/runlevels', 'etc/conf.d', 'etc/rc.conf', 'lib/rc', 'sbin/openrc',
                'sbin/openrc-init', 'sbin/openrc-run', 'sbin/openrc-shutdown', 'sbin/rc-service', 'sbin/rc-sstat',
                'sbin/rc-update', 'sbin/start-stop-daemon', 'sbin/supervise-daemon', 'bin/rc-status',
                'usr/bin/rc-status', 'etc/dbus-1/openwave-openrc-session.conf', 'etc/openwave/openrc-default-services',
                'etc/local.d')


def strip_openrc(rootfs, count):
    for relative in OPENRC_PATHS:
        path = rootfs / relative
        if path.is_symlink() or path.is_file():
            path.unlink()
        elif path.is_dir():
            shutil.rmtree(path)
        else:
            continue
        count[0] += 1


def render_upstream_units(manifest, rootfs, count):
    entries = json.loads(manifest.read_text())
    wanted = {}
    for entry in entries:
        source = ROOT / entry['source']
        name = source.name[:-3] if source.name.endswith('.in') else source.name
        text = source.read_text()
        for key, value in entry.get('vars', {}).items():
            text = text.replace(f'@{key}@', value)
        for before, after in entry.get('replace', {}).items():
            if before not in text:
                raise StageError(f'{source}: expected text not found: {before!r}')
            text = text.replace(before, after)
        leftover = re.findall(r'@[A-Za-z_]+@', text)
        if leftover:
            raise StageError(f'{source}: unresolved substitutions {sorted(set(leftover))}')
        scope = entry.get('scope', 'system')
        unit_dir = rootfs / 'usr/lib/systemd' / scope
        unit_dir.mkdir(parents=True, exist_ok=True)
        (unit_dir / name).write_text(text)
        os.chmod(unit_dir / name, 0o644)
        count[0] += 1
        for target in entry.get('wanted_by', []):
            wanted.setdefault((scope, target, 'WantedBy'), []).append(name)
        for line in text.splitlines():
            key, _, value = line.partition('=')
            if key in ('WantedBy', 'RequiredBy'):
                for target in value.split():
                    wanted.setdefault((scope, target, key), []).append(name)
            elif key == 'Alias':
                for alias in value.split():
                    link = unit_dir / alias
                    if link.is_symlink() or link.exists():
                        link.unlink()
                    link.symlink_to(name)
    for (scope, target, key), names in wanted.items():
        directory = rootfs / 'usr/lib/systemd' / scope / (target + ('.wants' if key == 'WantedBy' else '.requires'))
        directory.mkdir(parents=True, exist_ok=True)
        for name in names:
            link = directory / name
            if link.is_symlink() or link.exists():
                link.unlink()
            link.symlink_to(f'../{name}')


def main():
    parser = argparse.ArgumentParser(description='Overlay a built systemd stage onto a COPY of the OpenWave rootfs')
    parser.add_argument('--rootfs', type=Path, required=True)
    parser.add_argument('--stage', type=Path, default=DEFAULT_STAGE)
    parser.add_argument('--sysroot', type=Path, default=ROOT / 'toolchain/sysroot' / DEFAULT_TRIPLE)
    parser.add_argument('--units', type=Path, default=UNITS)
    parser.add_argument('--dbus-stage', type=Path, default=DEFAULT_DBUS_STAGE)
    parser.add_argument('--daemons-stage', type=Path)
    parser.add_argument('--rpms', type=Path, help='install the OpenWave system packages from this directory')
    args = parser.parse_args()
    rootfs = args.rootfs
    if rootfs.is_symlink() or not rootfs.is_dir():
        raise StageError(f'rootfs must be a real directory: {rootfs}')
    if rootfs.resolve() == (ROOT / 'rootfs').resolve():
        raise StageError('refusing to modify the repository rootfs; stage onto a copy')
    if not (args.stage / 'usr/lib/systemd/systemd').is_file():
        raise StageError(f'no systemd binary in {args.stage}; build //:system_stage with ./build-openwave')
    count = [0]
    merge(args.stage, rootfs, count)
    runtime_libraries(args.sysroot, rootfs, count)
    if args.units.is_dir():
        merge(args.units, rootfs, count)
    overlay_dbus(args.dbus_stage, rootfs, count)
    if args.daemons_stage:
        overlay_daemons(args.daemons_stage, rootfs, count)
    if args.rpms:
        subprocess.run([sys.executable, str(ROOT / 'scripts/install-rpms.py'), '--root', str(rootfs), '--rpms', str(args.rpms)], check=True)
    place(ROOT / 'config/network/NetworkManager.conf', rootfs / 'etc/NetworkManager/NetworkManager.conf')
    place(ROOT / 'userspace/waydroid/systemd/waydroid.tmpfiles.conf', rootfs / 'usr/lib/tmpfiles.d/waydroid.conf')
    count[0] += 2
    manifest = args.units / 'upstream-units.json'
    if manifest.is_file():
        render_upstream_units(manifest, rootfs, count)
    ensure_groups(rootfs)
    build_hwdb(args.stage, rootfs)
    strip_openrc(rootfs, count)
    link_init(rootfs)
    print(f'staged {count[0]} entries into {rootfs}')


if __name__ == '__main__':
    try:
        main()
    except StageError as error:
        print(f'stage-systemd-rootfs: {error}', file=sys.stderr)
        sys.exit(1)
