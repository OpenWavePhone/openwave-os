import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ZONE_FILES = ['africa', 'antarctica', 'asia', 'australasia', 'europe', 'northamerica', 'southamerica',
              'etcetera', 'factory', 'backward']
TABLES = ['zone.tab', 'zone1970.tab', 'zonenow.tab', 'iso3166.tab']


def write_if_changed(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    return True


def busybox(arguments):
    raw = Path(arguments.raw)
    stage = Path(arguments.stage)
    program = raw / 'bin' / 'busybox'
    if not program.is_file():
        raise SystemExit(f'{program} is missing')
    header = subprocess.run([arguments.readelf, '-h', str(program)], capture_output=True, text=True, check=True).stdout
    if arguments.machine not in header:
        raise SystemExit(f'{program} is not a {arguments.machine} ELF')
    names = ['sh'] + list(arguments.applet)
    for name in names:
        if not any(path.is_symlink() for path in raw.rglob(name)):
            raise SystemExit(f'the BusyBox install did not create the applet {name}')
    if stage.exists():
        shutil.rmtree(stage)
    (stage / 'bin').mkdir(parents=True)
    shutil.copy2(program, stage / 'bin' / 'busybox')
    for name in names:
        os.symlink('busybox', stage / 'bin' / name)
    digest = hashlib.sha256((stage / 'bin' / 'busybox').read_bytes()).hexdigest()
    text = f'{digest}  bin/busybox\n' + ''.join(f'bin/{name} -> busybox\n' for name in sorted(names))
    changed = write_if_changed(arguments.stamp, text)
    print(f'busybox stage: {len(names)} applets, {"updated" if changed else "unchanged"}')


def tzdata(arguments):
    source = Path(arguments.source)
    stage = Path(arguments.stage)
    version = (source / 'version').read_text().strip() if (source / 'version').is_file() else ''
    if version != arguments.version:
        raise SystemExit(f'expected IANA tzdata {arguments.version} in {source}, found {version or "none"}')
    inputs = [source / name for name in ZONE_FILES + TABLES + ['LICENSE', 'version']]
    for path in inputs:
        if not path.is_file():
            raise SystemExit(f'{path} is missing')
    if stage.exists():
        shutil.rmtree(stage)
    zoneinfo = stage / 'usr/share/zoneinfo'
    zoneinfo.mkdir(parents=True)
    subprocess.run([arguments.zic, '-d', str(zoneinfo)] + ZONE_FILES, cwd=source, check=True)
    if not (zoneinfo / arguments.timezone).is_file():
        raise SystemExit(f'unknown timezone: {arguments.timezone}')
    for name in TABLES:
        shutil.copy2(source / name, zoneinfo / name)
    licenses = stage / 'usr/share/licenses/tzdata'
    licenses.mkdir(parents=True)
    shutil.copy2(source / 'LICENSE', licenses / 'LICENSE')
    (stage / 'etc').mkdir()
    (stage / 'etc/timezone').write_text(arguments.timezone + '\n')
    os.symlink(f'../usr/share/zoneinfo/{arguments.timezone}', stage / 'etc/localtime')
    digest = hashlib.sha256()
    for path in inputs:
        digest.update(path.name.encode() + b'\0' + path.read_bytes())
    digest.update(arguments.timezone.encode())
    changed = write_if_changed(arguments.stamp, f'{version} {arguments.timezone} {digest.hexdigest()}\n')
    if arguments.depfile:
        escaped = ' '.join(str(path).replace(' ', '\\ ') for path in inputs)
        write_if_changed(arguments.depfile, f'{arguments.stamp}: {escaped}\n')
    print(f'tzdata {version} with {arguments.timezone}: {"updated" if changed else "unchanged"}')


def selinux_policy(arguments):
    root = Path(arguments.root).resolve()
    work = Path(arguments.work).resolve()
    shim = work / 'sdk'
    link = shim / 'sysroot' / arguments.triple
    link.parent.mkdir(parents=True, exist_ok=True)
    target = Path(arguments.sysroot).resolve()
    if link.is_symlink() and Path(os.readlink(link)) != target:
        link.unlink()
    if not link.is_symlink():
        link.symlink_to(target)
    environment = dict(os.environ, OPENWAVE_HOST_CC=arguments.host_cc, OPENWAVE_BUILD_JOBS=str(arguments.jobs))
    environment.pop('OPENWAVE_POLICY_EXTENSIONS', None)
    stage = Path(arguments.stage).resolve()
    result = subprocess.run([sys.executable, str(root / 'scripts/build-openwave-selinux.py'),
                             '--sdk', str(shim), '--target', arguments.triple,
                             '--stage', str(stage), '--output', str(work / 'build')],
                            env=environment, capture_output=True, text=True)
    sys.stdout.write(result.stdout)
    if result.returncode:
        sys.stderr.write(result.stderr)
        raise SystemExit(result.returncode)
    manifest = json.loads((work / 'build/build-manifest.json').read_text())
    inputs = sorted(str(root / name) if not Path(name).is_absolute() else name for name in manifest['inputs'])
    escaped = ' '.join(name.replace(' ', '\\ ') for name in inputs)
    write_if_changed(arguments.depfile, f'{arguments.stamp}: {escaped}\n')
    write_if_changed(arguments.stamp, manifest['policy_sha256'] + '\n')


def sdk_headers(arguments):
    source = Path(arguments.source)
    destination = Path(arguments.destination) / 'OpenWave'
    found = {}
    for library in sorted(source.glob('libopenwave-*')):
        for path in sorted(library.glob('*.h')):
            if path.name in found:
                raise SystemExit(f'two SDK headers named {path.name}: {found[path.name]} and {path}')
            found[path.name] = path
    destination.mkdir(parents=True, exist_ok=True)
    for stale in destination.iterdir():
        if stale.name not in found:
            stale.unlink()
    for name, path in found.items():
        link = destination / name
        if link.is_symlink() and Path(os.readlink(link)) == path.resolve():
            continue
        link.unlink(missing_ok=True)
        link.symlink_to(path.resolve())
    escaped = ' '.join(str(path).replace(' ', '\\ ') for path in found.values())
    write_if_changed(arguments.depfile, f'{arguments.stamp}: {escaped}\n')
    write_if_changed(arguments.stamp, '\n'.join(sorted(found)) + '\n')


def schemas(compiler, directories, target):
    """Compile the GSettings schemas of all directories into one file, the only form that programs read."""
    found = {}
    for directory in directories:
        for path in sorted(Path(directory).glob('*.xml')):
            if path.name in found:
                raise SystemExit(f'{path.name} is in {found[path.name].parent} and in {directory}')
            found[path.name] = path
    target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        for path in found.values():
            shutil.copyfile(path, Path(work, path.name))
        subprocess.run([compiler, '--strict', f'--targetdir={target}', work], check=True)
    (target / 'gschemas.compiled').chmod(0o644)
    return list(found.values())


def install_files(arguments):
    stage = Path(arguments.stage)
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    inputs = []
    pairs = []
    for item in arguments.file + arguments.program:
        origin, _, destination = item.partition('=')
        pairs.append((Path(origin), destination))
    programs = {item.partition('=')[2] for item in arguments.program}
    for item in arguments.glob:
        directory, destination, pattern = item.split('=', 2)
        matched = sorted(Path(directory).glob(pattern))
        if not matched:
            raise SystemExit(f'nothing matches {pattern} in {directory}')
        pairs.extend((path, f'{destination}/{path.name}') for path in matched)
    for origin, destination in pairs:
        if not origin.is_file():
            raise SystemExit(f'{origin} is missing')
        target = stage / destination
        if target.exists():
            raise SystemExit(f'{destination} is installed twice')
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(origin, target)
        target.chmod(0o755 if destination in programs else 0o644)
        inputs.append(origin)
    if arguments.compile_schemas:
        compiler, _, destination = arguments.compile_schemas.partition('=')
        if not destination:
            raise SystemExit('--compile-schemas needs COMPILER=DESTINATION')
        inputs += schemas(compiler, arguments.schemas, stage / destination)
        pairs += [(path, path.name) for path in inputs[len(pairs):]]
    digest = hashlib.sha256()
    for origin, destination in pairs:
        digest.update(destination.encode() + b'\0' + origin.read_bytes())
    escaped = ' '.join(str(path).replace(' ', '\\ ') for path in inputs)
    write_if_changed(arguments.depfile, f'{arguments.stamp}: {escaped}\n')
    write_if_changed(arguments.stamp, digest.hexdigest() + '\n')


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    command = commands.add_parser('busybox')
    command.add_argument('--raw', required=True)
    command.add_argument('--stage', required=True)
    command.add_argument('--readelf', required=True)
    command.add_argument('--machine', default='Advanced Micro Devices X86-64')
    command.add_argument('--applet', action='append', default=[])
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('tzdata')
    command.add_argument('--source', required=True)
    command.add_argument('--stage', required=True)
    command.add_argument('--zic', default='zic')
    command.add_argument('--version', required=True)
    command.add_argument('--timezone', required=True)
    command.add_argument('--depfile', default='')
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('sdk-headers')
    command.add_argument('--source', required=True)
    command.add_argument('--destination', required=True)
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('install-files')
    command.add_argument('--stage', required=True)
    command.add_argument('--file', action='append', default=[])
    command.add_argument('--glob', action='append', default=[])
    command.add_argument('--program', action='append', default=[], help='like --file, for something that is started')
    command.add_argument('--schemas', action='append', default=[])
    command.add_argument('--compile-schemas', metavar='COMPILER=DESTINATION')
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('selinux-policy')
    command.add_argument('--root', required=True)
    command.add_argument('--work', required=True)
    command.add_argument('--stage', required=True)
    command.add_argument('--sysroot', required=True)
    command.add_argument('--triple', required=True)
    command.add_argument('--host-cc', default='/usr/bin/cc')
    command.add_argument('--jobs', type=int, default=4)
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    arguments = parser.parse_args()
    {'busybox': busybox, 'tzdata': tzdata, 'selinux-policy': selinux_policy, 'sdk-headers': sdk_headers, 'install-files': install_files}[arguments.command](arguments)


if __name__ == '__main__':
    main()
