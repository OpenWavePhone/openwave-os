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
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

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
    else:
        sys.exit(f'{name}: unknown build type {build["type"]}')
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
    registry = json.loads((ROOT / 'packaging/packages.json').read_text())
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
