#!/usr/bin/env python3
"""Build the OpenWave system packages.

Every package is compiled with the OpenWave toolchain and the target sysroot,
installed into a private staging tree with DESTDIR (never onto the host) and
turned into an RPM from that tree. The registry is packaging/packages.json.

    source env.sh --build
    scripts/build-rpms.py                       # every package
    scripts/build-rpms.py openwave-permissiond  # one package
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package_registry

ROOT = Path(__file__).resolve().parents[1]
MACROS = ROOT / 'cross/rpm/macros.openwave'


def run(command, **options):
    print('+', ' '.join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], check=True, **options)


def host_rpm_environment(host):
    environment = dict(os.environ)
    if host:
        library = host / 'usr/lib/x86_64-linux-gnu'
        environment.update(
            PATH=f'{host}/usr/bin:' + environment['PATH'],
            LD_LIBRARY_PATH=f'{library}:' + environment.get('LD_LIBRARY_PATH', ''),
            RPM_CONFIGDIR=str(host / 'usr/lib/rpm'))
    return environment


def stage_tree(source, stage):
    shutil.copytree(source, stage, symlinks=True, dirs_exist_ok=True)


def stage_make(build, stage, triple):
    source = ROOT / build['path']
    run(['make', '-C', source, f'-j{os.environ.get("OPENWAVE_BUILD_JOBS", "4")}'])
    run(['make', '-C', source, 'install', f'DESTDIR={stage}'])
    for origin, destination in build.get('files', {}).items():
        target = stage / destination
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / origin, target)


def stage_cmake(build, stage, name, arch, triple):
    source = ROOT / build['path']
    sdk = Path(os.environ.get('OPENWAVE_SDK', ROOT / 'toolchain'))
    toolchain = sdk / 'cmake' / f'openwave-{arch}.cmake'
    if not toolchain.is_file():
        sys.exit(f'Missing CMake toolchain file {toolchain}')
    directory = ROOT / 'out/cmake' / triple / name
    if build.get('prebuild'):
        run(['bash', ROOT / build['prebuild']])
    arguments = [argument.replace('{root}', str(ROOT)) for argument in build.get('cmake_args', [])]
    run(['cmake', '-S', source, '-B', directory, '-G', 'Ninja', f'-DCMAKE_TOOLCHAIN_FILE={toolchain}',
         '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_INSTALL_PREFIX=/usr', *arguments])
    run(['cmake', '--build', directory])
    environment = dict(os.environ, DESTDIR=str(stage))
    for component in build.get('components') or [None]:
        run(['cmake', '--install', directory] + (['--component', component] if component else []), env=environment)


GLIBC = ('libc.so', 'libm.so', 'ld-linux', 'libdl', 'libpthread', 'librt', 'libgcc_s', 'libresolv', 'libutil',
         'libanl', 'libnss')


def needed_libraries(readelf, path):
    result = subprocess.run([str(readelf), '-d', str(path)], capture_output=True, text=True, check=True)
    return [line.split('[', 1)[1].split(']', 1)[0] for line in result.stdout.splitlines()
            if '(NEEDED)' in line and '[' in line]


def copy_library_chain(sysroot, name, stage):
    """Copy a library and the symlinks leading to it from the sysroot; return the real file in the stage."""
    for directory in ('usr/lib64', 'usr/lib', 'lib64', 'lib'):
        current = sysroot / directory / name
        if current.exists() or current.is_symlink():
            break
    else:
        sys.exit(f'{name} is not in the sysroot')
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


def finish_stage(name, build, stage, triple):
    """Bundle private libraries and sysroot data, then prune what the package must not ship.

    Every library a packaged binary needs must be named either in `libraries` (shipped by this
    package) or in `base_provided` (shipped by the platform); anything else fails the build.
    """
    sdk = Path(os.environ.get('OPENWAVE_SDK', ROOT / 'toolchain'))
    sysroot = sdk / 'sysroot' / triple
    readelf = sdk / 'bin/llvm-readelf'
    for relative in build.get('sysroot_files', []):
        source = sysroot / relative
        if not source.exists():
            sys.exit(f'{name}: {relative} is not in the sysroot')
        destination = stage / relative
        if source.is_dir():
            shutil.copytree(source, destination, dirs_exist_ok=True)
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
            sys.exit(f'{name}: {binary.relative_to(stage)} is missing from the stage')
        for library in needed_libraries(readelf, binary):
            if library.startswith(GLIBC) or library in provided:
                continue
            existing = stage / 'usr/lib64' / library
            if existing.exists():
                queue.append(existing.resolve())
            elif library in private:
                queue.append(copy_library_chain(sysroot, library, stage))
            else:
                sys.exit(f'{name}: {binary.name} needs {library}, which is neither bundled nor provided by the platform')
    for relative in build.get('prune', []):
        target = stage / relative
        if target.is_symlink() or target.is_file():
            target.unlink()
        else:
            shutil.rmtree(target, ignore_errors=True)


def stage_meson(build, stage, name, arch, triple):
    source = ROOT / build['path']
    sdk = Path(os.environ.get('OPENWAVE_SDK', ROOT / 'toolchain'))
    cross = sdk / 'cmake' / f'openwave-{arch}.ini'
    if not cross.is_file():
        sys.exit(f'Missing Meson cross file {cross}; run cross/generate-meson.py')
    directory = ROOT / 'out/meson' / triple / name
    command = ['meson', 'setup', directory, source, '--cross-file', cross,
               '--prefix', '/usr', '--libdir', 'lib64', '--buildtype', 'release',
               '-Db_ndebug=true']
    if (directory / 'build.ninja').is_file():
        command.append('--reconfigure')
    run(command)
    run(['meson', 'compile', '-C', directory])
    run(['meson', 'install', '-C', directory, '--no-rebuild', '--destdir', stage])


def build_package(name, entry, release, arch, triple, output, environment):
    stage = ROOT / 'out/rpm-stage' / triple / name
    shutil.rmtree(stage, ignore_errors=True)
    stage.mkdir(parents=True)
    build = entry['build']
    if build['type'] == 'tree':
        stage_tree(ROOT / build['path'], stage)
    elif build['type'] == 'make':
        stage_make(build, stage, triple)
    elif build['type'] == 'meson':
        stage_meson(build, stage, name, arch, triple)
    elif build['type'] == 'cmake':
        stage_cmake(build, stage, name, arch, triple)
    else:
        sys.exit(f'{name}: unknown build type {build["type"]}')
    finish_stage(name, build, stage, triple)
    top = ROOT / 'out/rpm-top' / triple / name
    shutil.rmtree(top, ignore_errors=True)
    top.mkdir(parents=True)
    run(['rpmbuild', '-bb', '--target', arch,
         '--define', f'_ow_macros {MACROS}',
         '--define', f'_topdir {top}',
         '--define', f'_ow_stage {stage}',
         '--define', f'_ow_version {entry["version"]}',
         '--define', f'_ow_release {release}',
         '--define', '_rpmformat 4',
         '--define', '_binary_payload w9.gzdio',
         '--define', '_binary_filedigest_algorithm 8',
         '--define', '_buildhost openwave-build',
         '--define', 'source_date_epoch_from_changelog 0',
         '--define', 'use_source_date_epoch_as_buildtime 1',
         '--define', '_source_date_epoch 1700000000',
         ROOT / entry['spec']], env=environment)
    output.mkdir(parents=True, exist_ok=True)
    for package in (top / 'RPMS').rglob('*.rpm'):
        shutil.copy2(package, output / package.name)
        print('built', output / package.name, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('packages', nargs='*')
    parser.add_argument('--triple', default=os.environ.get('OPENWAVE_TARGET_TRIPLE', 'x86_64-unknown-openwave'))
    parser.add_argument('--output', type=Path)
    parser.add_argument('--release', help='override the release of every package (for upgrade tests)')
    parser.add_argument('--host-rpm', type=Path, default=os.environ.get('OPENWAVE_HOST_RPM'))
    args = parser.parse_args()
    arch = args.triple.split('-', 1)[0]
    if arch not in ('x86_64', 'aarch64'):
        parser.error(f'Unsupported architecture: {arch}')
    registry = package_registry.load()
    selected = args.packages or list(registry['packages'])
    unknown = [name for name in selected if name not in registry['packages']]
    if unknown:
        parser.error('Unknown packages: ' + ', '.join(unknown))
    host = args.host_rpm or ROOT / 'out/appdeploy-test/host-rpm'
    host = Path(host).resolve() if Path(host).exists() else None
    if host is None and not shutil.which('rpmbuild'):
        sys.exit('rpmbuild not found; set OPENWAVE_HOST_RPM to a directory with usr/bin/rpmbuild')
    environment = host_rpm_environment(host)
    os.environ.update({key: environment[key] for key in ('PATH',)})
    output = args.output or ROOT / 'out/rpms' / args.triple
    for name in selected:
        build_package(name, registry['packages'][name], args.release or registry['release'], arch,
                      args.triple, output, environment)


if __name__ == '__main__':
    main()
