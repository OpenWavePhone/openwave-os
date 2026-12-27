import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

GLIBC = ('libc.so', 'libm.so', 'ld-linux', 'libdl', 'libpthread', 'librt', 'libgcc_s', 'libresolv',
         'libutil', 'libanl', 'libnss')


def write_if_changed(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def needed_libraries(readelf, path):
    result = subprocess.run([str(readelf), '-d', str(path)], capture_output=True, text=True, check=True)
    return [line.split('[', 1)[1].split(']', 1)[0] for line in result.stdout.splitlines()
            if '(NEEDED)' in line and '[' in line]


def copy_library_chain(sysroot, name, stage):
    for directory in ('usr/lib64', 'usr/lib', 'lib64', 'lib'):
        current = sysroot / directory / name
        if current.exists() or current.is_symlink():
            break
    else:
        raise SystemExit(f'{name} is not in the sysroot')
    while True:
        destination = stage / directory / current.name
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.is_symlink() or destination.exists():
            destination.unlink()
        if current.is_symlink():
            target = os.readlink(current)
            destination.symlink_to(target)
            current = current.parent / target
            continue
        shutil.copy2(current, destination)
        destination.chmod(0o755)
        return destination


def finish_stage(name, build, stage, sysroot, readelf):
    for relative in build.get('sysroot_files', []):
        source = sysroot / relative
        if not source.exists():
            raise SystemExit(f'{name}: {relative} is not in the sysroot')
        destination = stage / relative
        if source.is_dir():
            shutil.copytree(source, destination, symlinks=True, dirs_exist_ok=True)
            for path in [destination, *destination.rglob('*')]:
                if not path.is_symlink():
                    path.chmod(0o755 if path.is_dir() else 0o644)
        else:
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, destination)
            destination.chmod(0o644)
    private, provided = set(build.get('libraries', [])), set(build.get('base_provided', []))
    queue = [stage / relative for relative in build.get('elf', [])]
    seen = set()
    while queue:
        binary = queue.pop()
        if binary in seen:
            continue
        seen.add(binary)
        if not binary.exists():
            raise SystemExit(f'{name}: {binary.relative_to(stage)} is missing from the stage')
        for library in needed_libraries(readelf, binary):
            if library.startswith(GLIBC) or library in provided:
                continue
            existing = stage / 'usr/lib64' / library
            if existing.exists():
                queue.append(existing.resolve())
            elif library in private:
                queue.append(copy_library_chain(sysroot, library, stage))
            else:
                raise SystemExit(f'{name}: {binary.name} needs {library}, which is neither bundled nor provided')
    for relative in build.get('prune', []):
        target = stage / relative
        if target.is_symlink() or target.is_file():
            target.unlink()
        else:
            shutil.rmtree(target, ignore_errors=True)


def build(arguments):
    work = Path(arguments.work)
    stage = work / 'stage'
    top = work / 'top'
    for path in (stage, top):
        shutil.rmtree(path, ignore_errors=True)
    stage.mkdir(parents=True)
    inputs = [Path(arguments.spec), Path(arguments.macros)]
    for source in (arguments.tree, arguments.stage):
        if source:
            shutil.copytree(source, stage, symlinks=True, dirs_exist_ok=True)
    if arguments.tree:
        inputs += [path for path in Path(arguments.tree).rglob('*') if path.is_file() or path.is_symlink()]
    sysroot = Path(arguments.sysroot)
    if arguments.finish:
        finish_stage(arguments.name, json.loads(Path(arguments.finish).read_text()), stage, sysroot,
                     Path(arguments.readelf))
    library_path = ':'.join(str(sysroot / directory) for directory in ('usr/lib64', 'lib64', 'usr/lib'))
    loader = next((path for directory in ('lib64', 'lib') for path in sorted((sysroot / directory).glob('ld-linux-*.so.*'))), None)
    if loader is None:
        raise SystemExit(f'{sysroot} has no program loader')
    environment = dict(os.environ, RPM_CONFIGDIR=str(sysroot / 'usr/lib/rpm'))
    command = [str(loader), '--library-path', library_path, str(sysroot / 'usr/bin/rpmbuild'),
               '-bb', '--target', arguments.arch,
               '--define', f'_ow_macros {arguments.macros}',
               '--define', f'_topdir {top}',
               '--define', f'_ow_stage {stage}',
               '--define', f'_ow_version {arguments.version}',
               '--define', f'_ow_release {arguments.release}',
               '--define', '_rpmformat 4',
               '--define', '_binary_payload w9.gzdio',
               '--define', '_binary_filedigest_algorithm 8',
               '--define', '_buildhost openwave-build',
               '--define', 'source_date_epoch_from_changelog 0',
               '--define', 'use_source_date_epoch_as_buildtime 1',
               '--define', '_source_date_epoch 1700000000',
               arguments.spec]
    result = subprocess.run(command, env=environment, capture_output=True, text=True)
    if result.returncode:
        sys.stderr.write(result.stdout + result.stderr)
        raise SystemExit(result.returncode)
    built = sorted((top / 'RPMS').rglob('*.rpm'))
    if len(built) != 1:
        raise SystemExit(f'{arguments.name}: expected one RPM, found {[path.name for path in built]}')
    output = Path(arguments.output)
    if built[0].name != output.name:
        raise SystemExit(f'{arguments.name}: built {built[0].name}, expected {output.name}')
    output.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(built[0], output)
    escaped = ' '.join(str(path).replace(' ', '\\ ') for path in inputs)
    write_if_changed(arguments.depfile, f'{os.path.relpath(output)}: {escaped}\n')
    write_if_changed(arguments.stamp, built[0].name + '\n')
    print(f'{arguments.name}: {built[0].name}')


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    command = commands.add_parser('build')
    command.add_argument('--name', required=True)
    command.add_argument('--spec', required=True)
    command.add_argument('--macros', required=True)
    command.add_argument('--version', required=True)
    command.add_argument('--release', required=True)
    command.add_argument('--arch', required=True)
    command.add_argument('--sysroot', required=True)
    command.add_argument('--readelf', default='')
    command.add_argument('--tree', default='')
    command.add_argument('--stage', default='')
    command.add_argument('--finish', default='')
    command.add_argument('--work', required=True)
    command.add_argument('--output', required=True)
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    arguments = parser.parse_args()
    {'build': build}[arguments.command](arguments)


if __name__ == '__main__':
    main()
