import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path


def write_if_changed(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    return True


def escape(path):
    return str(path).replace(' ', '\\ ')


def host_path(sdk):
    return f'{Path(sdk) / "bin"}:{os.environ["PATH"]}:/usr/sbin:/sbin'


def run(command, environment, root):
    print('+', ' '.join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], check=True, env=environment, cwd=root, stdin=subprocess.DEVNULL)


def depfile_inputs(roots):
    found = []
    for entry in roots:
        path = Path(entry)
        if path.is_file():
            found.append(path)
            continue
        for current, dirs, names in os.walk(path):
            for name in names:
                candidate = Path(current) / name
                if candidate.is_file() and not candidate.is_symlink() and not set(str(candidate)) & set('^\n\r\t'):
                    found.append(candidate)
    return found


def prepare(arguments):
    root = Path(arguments.root).resolve()
    sdk = Path(arguments.sdk).resolve()
    work = Path(arguments.work).resolve()
    source = Path(arguments.rootfs).resolve()
    if not (source / 'System/Applications/com.openwave.shell/bin/ocean-launcher').is_file():
        raise SystemExit(f'{source} has no launcher; build //:rootfs first')
    if work.exists() or work.is_symlink():
        shutil.rmtree(work)
    work.parent.mkdir(parents=True, exist_ok=True)
    run(['cp', '-a', '--', source, work], os.environ, root)
    environment = dict(os.environ)
    environment.update({
        'PATH': host_path(sdk),
        'OPENWAVE_SDK': str(sdk),
        'OPENWAVE_TARGET_TRIPLE': arguments.triple,
        'OPENWAVE_BOOT_BUILD': str(Path(arguments.boot_build).resolve()),
        'OPENWAVE_RPM_DIR': str(Path(arguments.rpms).resolve()),
        'OPENWAVE_RUNTIME_STAGE': str(Path(arguments.daemons_stage).resolve()),
        'OPENWAVE_SYSTEMD_STAGE': str(Path(arguments.systemd_stage).resolve()),
        'OPENWAVE_DBUS_STAGE': str(Path(arguments.dbus_stage).resolve()),
        'OPENWAVE_SYSTEMD_SYSROOT': str(Path(arguments.sysroot).resolve()),
    })
    if arguments.host_rpm:
        environment['OPENWAVE_HOST_RPM'] = str(Path(arguments.host_rpm).resolve())
    run([sys.executable, '-B', root / 'scripts/prepare-openwave-boot.py', '--rootfs', work, '--sdk', sdk,
         '--target', arguments.triple], environment, root)
    run([sys.executable, '-B', root / 'scripts/validate-systemd-rootfs.py', work], environment, root)
    run([sys.executable, '-B', root / 'scripts/build-openwave-selinux.py', '--verify-only', '--sdk', sdk,
         '--target', arguments.triple, '--stage', work], environment, root)
    write_if_changed(arguments.stamp, tree_digest(work) + '\n')
    inputs = depfile_inputs(list(arguments.input_root) + [arguments.rootfs, arguments.systemd_stage,
                                                          arguments.dbus_stage, arguments.daemons_stage,
                                                          arguments.rpms])
    write_if_changed(arguments.depfile, f'{arguments.stamp}: ' + ' '.join(escape(path) for path in inputs) + '\n')


def tree_digest(root):
    digest = hashlib.sha256()
    root = Path(root)
    for directory, names, files in os.walk(root):
        names.sort()
        for name in sorted(files) + names:
            path = Path(directory) / name
            status = path.lstat()
            digest.update(f'{path.relative_to(root)}\0{status.st_mode}\0{status.st_uid}\0{status.st_gid}\0'.encode())
            if path.is_symlink():
                digest.update(os.readlink(path).encode())
            elif path.is_file():
                digest.update(file_digest(path).encode())
    return digest.hexdigest()


def free_gb(directory):
    status = os.statvfs(directory)
    return status.f_bavail * status.f_frsize // (1 << 30)


def file_digest(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1 << 22), b''):
            digest.update(block)
    return digest.hexdigest()


def disks(arguments):
    import fcntl
    import tempfile
    root = Path(arguments.root).resolve()
    sdk = Path(arguments.sdk).resolve()
    tree = Path(arguments.tree).resolve()
    output = Path(arguments.output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    lock = open(output / '.build.lock', 'w')
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        raise SystemExit('Another disk build is already running.')
    free = free_gb(output)
    if free < arguments.min_free_gb:
        raise SystemExit(f'Only {free} GiB free in {output}; not building.')
    environment = dict(os.environ)
    environment.update({
        'PATH': host_path(sdk),
        'OPENWAVE_SDK': str(sdk),
        'OPENWAVE_TARGET_TRIPLE': arguments.triple,
        'OPENWAVE_IMAGE_SIZE': arguments.image_size,
        'OPENWAVE_DATA_SIZE': arguments.data_size,
        'ROOT': str(root),
    })
    work = Path(tempfile.mkdtemp(prefix='.new.', dir=output))
    try:
        system, data = work / 'system.img', work / 'userdata.img'
        script = f'source "{root}/scripts/steps/image-functions.sh"; make_split_images "$1" "$2" "$3"'
        run(['bash', '-Eeuo', 'pipefail', '-c', script, '_', tree, system, data], environment, root)
        run([sys.executable, '-B', root / 'scripts/build-openwave-selinux.py', '--verify-only', '--sdk', sdk,
             '--target', arguments.triple, '--stage', tree], environment, root)
        target = output / 'system.img'
        if target.is_file():
            os.replace(target, output / 'system.img.previous')
        os.replace(system, target)
        for suffix in ('.label.log',):
            if Path(str(system) + suffix).is_file():
                os.replace(str(system) + suffix, str(target) + suffix)
        if (output / 'userdata.img').is_file():
            print('Kept your existing userdata disk.')
        else:
            os.replace(data, output / 'userdata.img')
            if Path(str(data) + '.label.log').is_file():
                os.replace(str(data) + '.label.log', str(output / 'userdata.img') + '.label.log')
        guide = root / 'scripts/steps/disks.md'
        shutil.copyfile(guide, output / 'MOUNTING.md')
    finally:
        shutil.rmtree(work, ignore_errors=True)
    write_if_changed(arguments.stamp, file_digest(output / 'system.img') + '\n')
    print(f'System disk:   {output / "system.img"}')
    print(f'Userdata disk: {output / "userdata.img"}')


def main():
    os.umask(0o022)
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    command = commands.add_parser('prepare')
    command.add_argument('--root', required=True)
    command.add_argument('--sdk', required=True)
    command.add_argument('--triple', required=True)
    command.add_argument('--rootfs', required=True)
    command.add_argument('--work', required=True)
    command.add_argument('--boot-build', required=True)
    command.add_argument('--rpms', required=True)
    command.add_argument('--daemons-stage', required=True)
    command.add_argument('--systemd-stage', required=True)
    command.add_argument('--dbus-stage', required=True)
    command.add_argument('--sysroot', required=True)
    command.add_argument('--host-rpm', default='')
    command.add_argument('--input-root', action='append', default=[])
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('disks')
    command.add_argument('--root', required=True)
    command.add_argument('--sdk', required=True)
    command.add_argument('--triple', required=True)
    command.add_argument('--tree', required=True)
    command.add_argument('--output', required=True)
    command.add_argument('--image-size', default='3G')
    command.add_argument('--data-size', default='16G')
    command.add_argument('--min-free-gb', type=int, default=12)
    command.add_argument('--stamp', required=True)
    arguments = parser.parse_args()
    {'prepare': prepare, 'disks': disks}[arguments.command](arguments)


if __name__ == '__main__':
    main()
