#!/usr/bin/env python3
"""Offline lifecycle tests of the OpenWave system packages.

Exercises clean install, upgrade, removal, reinstall, dependency protection and
file ownership against a scratch root, with the scriptlets enabled (the root has
a shell but no running systemd, so they must do nothing). Nothing is installed
on the host and nothing is started.

    scripts/test-rpms.py --first out/rpms/x86_64-unknown-openwave --second out/rpms-test/r2
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DBPATH = '/usr/lib/sysimage/rpm'
PACKAGES = ['openwave-platform', 'openwave-filesystem', 'openwave-runtime', 'openwave-appdeploy', 'openwave-appd', 'openwave-promptd', 'openwave-permissiond']
BINARY = 'System/Services/com.openwave.permissiond/bin/permissiond'
UNIT = 'usr/lib/systemd/system/com.openwave.permissiond.service'
VENDOR_LINK = 'usr/lib/systemd/system/multi-user.target.wants/com.openwave.permissiond.service'
ENABLED = 'etc/systemd/system/multi-user.target.wants/com.openwave.permissiond.service'
DATA = 'Data/System/Services/com.openwave.permissiond/policies.json'

failures = []


def check(condition, message):
    print(('PASS ' if condition else 'FAIL ') + message, flush=True)
    if not condition:
        failures.append(message)


def environment(host):
    env = dict(os.environ)
    if host:
        env.update(PATH=f'{host}/usr/bin:' + env['PATH'],
                   LD_LIBRARY_PATH=f'{host}/usr/lib/x86_64-linux-gnu:' + env.get('LD_LIBRARY_PATH', ''),
                   RPM_CONFIGDIR=str(host / 'usr/lib/rpm'))
    return env


class Root:
    def __init__(self, path, host):
        self.path, self.env = path, environment(host)

    def rpm(self, *arguments, check_exit=True):
        command = ['unshare', '-Ur', 'rpm', '--root', str(self.path), '--dbpath', DBPATH, '--nosignature', *arguments]
        result = subprocess.run(command, env=self.env, capture_output=True, text=True)
        if check_exit and result.returncode:
            print(result.stdout + result.stderr)
            raise SystemExit(f'rpm failed: {" ".join(arguments)}')
        return result

    def installed(self):
        result = self.rpm('-qa', '--qf', '%{NAME}-%{VERSION}-%{RELEASE}\n')
        return sorted(result.stdout.split())

    def has(self, relative):
        return os.path.lexists(self.path / relative)


def install_shell(target):
    """Copy the host's dash with the libraries it needs, so scriptlets can run in the scratch root."""
    shell = Path('/usr/bin/dash')
    needed = [shell]
    for line in subprocess.run(['ldd', str(shell)], capture_output=True, text=True, check=True).stdout.splitlines():
        for field in line.split():
            if field.startswith('/') and Path(field).exists():
                needed.append(Path(field))
    for source in needed:
        destination = target / str(source).lstrip('/')
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
    (target / 'bin').mkdir(exist_ok=True)
    (target / 'bin/sh').symlink_to('../usr/bin/dash')


def packages(directory):
    return [next(iter(sorted(directory.glob(f'{name}-[0-9]*.rpm')))) for name in PACKAGES]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--first', type=Path, required=True)
    parser.add_argument('--second', type=Path, required=True, help='directory with newer releases of the same packages')
    parser.add_argument('--host-rpm', type=Path, default=os.environ.get('OPENWAVE_HOST_RPM'))
    args = parser.parse_args()
    host = args.host_rpm or ROOT / 'out/appdeploy-test/host-rpm'
    host = Path(host).resolve() if Path(host).exists() else None
    first, second = packages(args.first.resolve()), packages(args.second.resolve())

    work = Path(tempfile.mkdtemp(prefix='openwave-rpm-test-', dir=ROOT / 'out'))
    try:
        target = work / 'root'
        # A root with a shell so the scriptlets really run, but no systemd.
        install_shell(target)
        root = Root(target, host)

        print('== clean install')
        root.rpm('-i', *map(str, first))
        check(root.installed() == sorted(p.name.removesuffix('.rpm').rsplit('.', 1)[0] for p in first),
              'every package is recorded in the database')
        check(root.has(BINARY) and os.access(target / BINARY, os.X_OK), 'permissiond is installed under its service directory')
        check(not root.has('System/Services/permissiond'), 'no flat executable at the old path')
        check(root.has(UNIT) and not root.has(VENDOR_LINK), 'the unit is installed without a hard-wired enablement link')
        check(root.has('usr/lib/systemd/system-preset/50-com.openwave.permissiond.preset'), 'the preset is installed')
        check(root.has('System/Services/com.openwave.appd/bin/appd') and root.has('System/Services/com.openwave.appd/bin/openwave-namespace-keeper')
              and not root.has('System/Services/appd') and not root.has('System/Services/openwave-namespace-keeper'),
              'appd installs under its service directory and leaves no flat executables')
        check(root.has('System/Services/openwave-launch') and root.has('usr/lib/systemd/system/com.openwave.appd.service')
              and root.has('usr/lib/systemd/system-preset/50-com.openwave.appd.preset'),
              'the stable launcher entrypoint, appd unit and preset are installed')
        check(root.has('System/Services/com.openwave.promptd/bin/promptd') and not root.has('System/Services/promptd'),
              'promptd installs under its service directory')
        check(root.has('usr/lib/systemd/user/com.openwave.promptd.service') and root.has('usr/lib/systemd/user-preset/50-com.openwave.promptd.preset')
              and not root.has('usr/lib/systemd/user/default.target.wants'),
              'promptd ships a user unit and a user preset, with no hard-wired enablement link')
        check(root.has('System/Services/com.openwave.appdeploy/bin/appdeploy-helper') and root.has('usr/bin/appdeploy')
              and root.has('usr/lib64/libappdeploy.so.0') and root.has('usr/lib64/librpm.so.10') and root.has('usr/lib/rpm/macros')
              and not root.has('usr/libexec/openwave-appdeploy') and not root.has('usr/include'),
              'appdeploy installs its helper below the service directory, with its private libraries and rpm data')
        check(root.has('etc/appdeploy/keys/application/openwave-developer.asc') and root.has('etc/rpm/macros.appdeploy')
              and root.has('usr/lib/tmpfiles.d/com.openwave.appdeploy.conf') and not root.has('var/lib/appdeploy') and not root.has('var/cache/appdeploy'),
              'appdeploy ships its trust keys and macros, and creates no state in the system image')
        check(not root.has('usr/lib64/libselinux.so.1') and not root.has('usr/lib64/libcrypto.so.3'),
              'appdeploy does not carry libraries the platform provides')
        for package in ('openwave-appdeploy', 'openwave-appd', 'openwave-promptd'):
            result = root.rpm('-V', package, check_exit=False)
            check(result.returncode == 0 and not result.stdout.strip(), f'rpm -V reports no differences for {package}')
        check(root.has('usr/lib/tmpfiles.d/com.openwave.permissiond.conf'), 'tmpfiles rule is installed')
        check(root.has('usr/lib/sysimage/rpm/rpmdb.sqlite') and not root.has('var/lib/rpm'),
              'the database lives inside the system image path, not under /var')
        check(not root.has('Data/System') and not root.has('var/lib/openwave'),
              'no persistent data is created in the system image')
        verify = root.rpm('-V', 'openwave-permissiond', check_exit=False)
        check(verify.returncode == 0 and not verify.stdout.strip(), 'rpm -V reports no differences')
        mode = (target / BINARY).stat().st_mode & 0o7777
        check(mode == 0o755, f'executable mode is 0755 (is {mode:o})')
        listing = root.rpm('-ql', 'openwave-permissiond').stdout.split()
        check(all(not line.startswith(('/Data', '/var')) for line in listing), 'the package owns nothing on the userdata image')
        check(not root.has('run') and not root.has('etc/systemd'), 'scriptlets created nothing and started nothing offline')
        check(not root.has(ENABLED), 'installing alone enables nothing')
        subprocess.run(['systemctl', f'--root={target}', 'preset', 'com.openwave.permissiond.service'], check=True, capture_output=True)
        enabled = subprocess.run(['systemctl', f'--root={target}', 'is-enabled', 'com.openwave.permissiond.service'], capture_output=True, text=True)
        check(enabled.stdout.strip() == 'enabled' and (target / ENABLED).is_symlink(), 'applying the preset enables the unit offline')
        subprocess.run(['systemctl', f'--root={target}', '--global', 'preset', 'com.openwave.promptd.service'], check=True, capture_output=True)
        check((target / 'etc/systemd/user/default.target.wants/com.openwave.promptd.service').is_symlink(),
              'applying the user preset enables promptd for every user session')

        print('== persistent data survives the whole lifecycle')
        (target / DATA).parent.mkdir(parents=True)
        (target / DATA).write_text('{"policies": ["kept"]}\n')

        print('== upgrade')
        root.rpm('-U', *map(str, second))
        check(root.installed() == sorted(p.name.removesuffix('.rpm').rsplit('.', 1)[0] for p in second),
              'the second release replaced the first, with no duplicate entries')
        check(root.has(BINARY) and root.has(UNIT) and (target / ENABLED).is_symlink(), 'files and enablement are in place after the upgrade')
        check((target / DATA).read_text() == '{"policies": ["kept"]}\n', 'persistent data is untouched by the upgrade')
        check(root.rpm('-V', 'openwave-permissiond', check_exit=False).returncode == 0, 'rpm -V is clean after the upgrade')

        print('== removal of permissiond')
        root.rpm('-e', 'openwave-permissiond')
        check(not root.has(BINARY) and not root.has('System/Services/com.openwave.permissiond'),
              'its executable and service directory are gone')
        check(not root.has(UNIT) and not root.has('usr/lib/systemd/system-preset/50-com.openwave.permissiond.preset') and not root.has('usr/lib/tmpfiles.d/com.openwave.permissiond.conf'),
              'unit, preset and tmpfiles rule are gone')
        check(root.has('System/Services/openwave-identityd') and root.has('System/Services'),
              'shared packages and shared directories remain')
        check((target / DATA).read_text() == '{"policies": ["kept"]}\n', 'persistent data is untouched by the removal')

        permissiond_rpm = next(p for p in second if p.name.startswith('openwave-permissiond-'))

        print('== reinstall')
        root.rpm('-i', str(permissiond_rpm))
        check(root.has(BINARY) and root.has(UNIT), 'permissiond installs again')
        check((target / DATA).read_text() == '{"policies": ["kept"]}\n', 'persistent data is intact after reinstall')
        root.rpm('-i', '--replacepkgs', str(permissiond_rpm))
        check(root.installed().count(next(n for n in root.installed() if n.startswith('openwave-permissiond'))) == 1,
              'reinstalling the same release keeps a single entry')

        print('== dependency protection')
        refused = root.rpm('-e', 'openwave-filesystem', check_exit=False)
        check(refused.returncode != 0 and root.has('System/Services'), 'openwave-filesystem cannot be removed while permissiond needs it')
        refused = root.rpm('-e', 'openwave-runtime', check_exit=False)
        check(refused.returncode != 0 and root.has('System/Services/openwave-identityd'), 'openwave-runtime cannot be removed while permissiond needs it')
        refused = root.rpm('-e', 'openwave-appd', check_exit=False)
        check(refused.returncode != 0 and root.has('System/Services/com.openwave.appd/bin/appd'), 'openwave-appd cannot be removed while permissiond needs it')
        refused = root.rpm('-e', 'openwave-appdeploy', check_exit=False)
        check(refused.returncode != 0 and root.has('System/Services/com.openwave.appdeploy/bin/appdeploy-helper'), 'openwave-appdeploy cannot be removed while appd needs it')
        bare = Root(work / 'bare', host)
        (work / 'bare').mkdir()
        refused = bare.rpm('-i', str(permissiond_rpm), check_exit=False)
        check(refused.returncode != 0 and not bare.has(BINARY), 'permissiond cannot be installed without its dependencies')

        print('== file ownership')
        owners = {}
        for name in PACKAGES:
            for line in root.rpm('-ql', '--dump', name).stdout.splitlines():
                fields = line.split()
                if len(fields) >= 9 and not stat_is_dir(fields[4]):
                    owners.setdefault(fields[0], []).append(name)
        overlap = {path: names for path, names in owners.items() if len(names) > 1}
        check(not overlap, 'no file is owned by two packages' + (f': {overlap}' if overlap else ''))
        unowned = [p for p in (target / 'System').rglob('*') if p.is_file()
                   and root.rpm('-qf', '/' + str(p.relative_to(target)), check_exit=False).returncode]
        check(not unowned, 'every file below /System is owned by a package' + (f': {unowned}' if unowned else ''))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print(f'{len(failures)} failure(s)')
    sys.exit(1 if failures else 0)


def stat_is_dir(mode):
    return int(mode, 8) & 0o170000 == 0o040000


if __name__ == '__main__':
    main()
