#!/usr/bin/env python3
"""Boot tests of the RPM-managed system services, with SELinux enforcing.

Builds two system images from different package releases, seeds a legacy
policy store into one userdata image, boots the first system on it, replaces
the system image with the second one on the same userdata and compares what
the guest reports. Everything runs on scratch images below out/.

    scripts/test-rpm-guest.py --second out/rpms-test/r2
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SEED = b'{"schemaVersion":1,"policies":[{"id":"org.test.seed","permission":"files.read","decision":"allow"}]}\n'
LABELS = {
    '/lib/openwave': 'openwave_state_t',
    '/lib/openwave/permissions': 'openwave_permission_state_t',
    '/lib/openwave/permissions/policies.json': 'openwave_permission_state_t',
}
failures = []


def check(condition, message):
    print(('PASS ' if condition else 'FAIL ') + message, flush=True)
    if not condition:
        failures.append(message)


def run(command, **options):
    print('+', ' '.join(str(part) for part in command), flush=True)
    return subprocess.run([str(part) for part in command], check=True, **options)


def debugfs(image, *commands):
    for command in commands:
        subprocess.run(['debugfs', '-w', '-R', command, str(image)], check=True, capture_output=True)


def build_image(name, rpm_dir):
    image = ROOT / 'out/systemd-test' / f'{name}.img'
    for path in (image, image.with_name(f'{name}-data.img')):
        path.unlink(missing_ok=True)
    work = ROOT / 'out/systemd-test' / f'work-{name}'
    shutil.rmtree(work, ignore_errors=True)
    env = dict(os.environ, OPENWAVE_TEST_RPM='1', OPENWAVE_RPM_DIR=str(rpm_dir),
               OPENWAVE_DAEMONS_STAGE=os.environ.get('OPENWAVE_DAEMONS_STAGE', str(ROOT / 'out/systemd-test/daemons-stage4')))
    log = ROOT / 'out/logs' / f'{name}.log'
    with log.open('w') as output:
        subprocess.run(['bash', str(ROOT / 'scripts/make-systemd-image.sh'), str(ROOT / 'rootfs'), str(work), str(image)],
                       check=True, env=env, stdout=output, stderr=subprocess.STDOUT)
    return image, image.with_name(f'{name}-data.img')


def seed_legacy_store(data):
    """Put a policy store of an earlier release into /var/lib/openwave/permissions of the userdata image."""
    seed = Path(tempfile.mkstemp(prefix='seed-', dir=ROOT / 'out')[1])
    seed.write_bytes(SEED)
    base = '/SystemData/var'
    debugfs(data, f'mkdir {base}/lib/openwave', f'mkdir {base}/lib/openwave/permissions',
            f'write {seed} {base}/lib/openwave/permissions/policies.json',
            f'sif {base}/lib/openwave mode 040700', f'sif {base}/lib/openwave/permissions mode 040700',
            f'sif {base}/lib/openwave/permissions/policies.json mode 0100600')
    for path, label in LABELS.items():
        value = f'system_u:object_r:{label}:s0'
        debugfs(data, f'ea_set {base}{path} security.selinux "{value}"')
    seed.unlink()


def boot(system, data, output, marker):
    shutil.rmtree(output, ignore_errors=True)
    subprocess.run([sys.executable, str(ROOT / 'scripts/test-systemd-boot.py'), '--image', str(system),
                    '--data-image', str(data), '--output', str(output), '--selinux', 'enforcing',
                    '--keep-changes', '--memory', '2048', '--smp', '2', '--seconds', '150',
                    '--extra', f'openwave.rpmtest={marker}', '--audit-unlimited'], check=True)
    text = (output / 'serial.log').read_text(errors='replace')
    text = re.sub(r'\x1b\[[0-9;?:]*[A-Za-z]', '', text).replace('\r', '\n')
    return text


def settle(image):
    """Replay the ext4 journal of an image whose guest was stopped abruptly, so debugfs sees every write."""
    subprocess.run(['e2fsck', '-fp', str(image)], capture_output=True)


def read_file(image, path):
    result = subprocess.run(['debugfs', '-R', f'cat {path}', str(image)], capture_output=True)
    return result.stdout


def label_of(image, path):
    result = subprocess.run(['debugfs', '-R', f'ea_get {path} security.selinux', str(image)], capture_output=True, text=True)
    match = re.search(r'system_u:object_r:([a-z_]+):s0', result.stdout + result.stderr)
    return match.group(1) if match else None


def collect(text):
    lines = [line.split('RPMTEST ', 1)[1].strip() for line in text.splitlines() if 'RPMTEST ' in line and 'audit:' not in line]
    results = {}
    for line in lines:
        if line.startswith(('PASS ', 'FAIL ')):
            results[line[5:]] = line.startswith('PASS ')
    digest = next((line.split()[1] for line in lines if line.startswith('sha256 ')), None)
    return results, digest, lines


def database_release(image, package):
    """Read the release of a package straight from the RPM database inside a system image."""
    with tempfile.TemporaryDirectory(dir=ROOT / 'out') as directory:
        root = Path(directory)
        target = root / 'usr/lib/sysimage/rpm'
        target.mkdir(parents=True)
        subprocess.run(['debugfs', '-R', f'dump /usr/lib/sysimage/rpm/rpmdb.sqlite {target}/rpmdb.sqlite', str(image)],
                       check=True, capture_output=True)
        host = ROOT / 'out/appdeploy-test/host-rpm'
        env = dict(os.environ, PATH=f'{host}/usr/bin:' + os.environ['PATH'],
                   LD_LIBRARY_PATH=f'{host}/usr/lib/x86_64-linux-gnu:' + os.environ.get('LD_LIBRARY_PATH', ''),
                   RPM_CONFIGDIR=str(host / 'usr/lib/rpm'))
        result = subprocess.run(['rpm', '--root', str(root), '--dbpath', '/usr/lib/sysimage/rpm', '-q', '--qf',
                                 '%{VERSION}-%{RELEASE}', package], env=env, capture_output=True, text=True)
        return result.stdout.strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--first', type=Path, default=ROOT / 'out/rpms/x86_64-unknown-openwave')
    parser.add_argument('--second', type=Path, required=True)
    args = parser.parse_args()

    system_a, data_a = build_image('rpm-a', args.first.resolve())
    system_b, _ = build_image('rpm-b', args.second.resolve())
    data = ROOT / 'out/systemd-test/rpm-data.img'
    data.unlink(missing_ok=True)
    run(['cp', '--sparse=always', data_a, data])
    seed_legacy_store(data)
    texts = []

    state = '/System/Services/com.openwave.permissiond'
    legacy = '/SystemData/var/lib/openwave/permissions/policies.json'
    for number, (system, marker) in enumerate(((system_a, '1'), (system_b, '2')), start=1):
        print(f'== boot {number}: ' + ('first release, legacy store seeded' if number == 1
                                       else 'system image replaced by the second release, same userdata'), flush=True)
        text = boot(system, data, ROOT / f'out/systemd-test/boot-rpm-{number}', marker)
        texts.append(text)
        results, _, lines = collect(text)
        check(bool(results), f'boot {number}: the guest ran the lifecycle checks')
        for name, ok in results.items():
            check(ok, f'boot {number}: {name}')
        for line in lines:
            if line.startswith('detail '):
                print('     ' + line)
        settle(data)
        check(read_file(data, state + '/policies.json') == SEED, f'boot {number}: the policy store on the userdata image equals the seeded legacy store')
        check(read_file(data, legacy) == SEED, f'boot {number}: the legacy store is still there, unchanged')
        check(label_of(data, state) == 'openwave_permission_state_t', f'boot {number}: the service data directory carries the persistent label')
        check(label_of(data, state + '/policies.json') == 'openwave_permission_state_t', f'boot {number}: the policy file carries the persistent label')
        migrated = 'migrated the earlier policy store' in text
        check(migrated == (number == 1), f'boot {number}: ' + ('the earlier store was migrated' if number == 1 else 'nothing was migrated again'))
        settle(system)
        check(label_of(system, '/System/Services/com.openwave.permissiond/bin/permissiond') == 'openwave_permissiond_exec_t',
              f'boot {number}: the executable in the system image carries the service label')
    print('== package databases inside the system images', flush=True)
    release_a = database_release(system_a, 'openwave-permissiond')
    release_b = database_release(system_b, 'openwave-permissiond')
    check(release_a == '1.0.0-1', f'image A records permissiond 1.0.0-1 (is {release_a!r})')
    check(release_b == '1.0.0-2', f'image B records permissiond 1.0.0-2 (is {release_b!r})')
    # Denials caused by the test's own commands (journalctl, the poweroff) and the known launcher signal are not counted.
    # Boot 2 also meets the private temp directories boot 1 left behind because the harness stops QEMU instead of shutting down.
    noise = re.compile(r'comm="(journalctl|openwave-test-r|sha256sum)"|function="method_poweroff"|comm="ocean-launcher".*tclass=process'
                       r'|comm="systemd-tmpfile".*systemd-private-')
    denials = [[line.split('avc:  denied', 1)[1][:200] for line in text.splitlines()
                if 'avc:  denied' in line and not noise.search(line)] for text in texts]
    check(denials == [[], []], 'no unexpected SELinux denials in either boot' + (f': {denials}' if denials != [[], []] else ''))
    print(f'{len(failures)} failure(s)')
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
