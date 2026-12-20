#!/usr/bin/env python3
import argparse
import json
import os
import platform
import re
import struct
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import toolchain_tools as common

SCHEMA = 1
HOST_ARCHITECTURES = {'x86_64': 'x86_64', 'amd64': 'x86_64', 'aarch64': 'aarch64', 'arm64': 'aarch64'}
ELF_MACHINES = {'x86_64': 62, 'aarch64': 183}
BACKEND_NAMES = {'x86_64': 'x86-64', 'aarch64': 'aarch64'}
TARGET_TRIPLES = {'x86_64': 'x86_64-linux-gnu', 'aarch64': 'aarch64-linux-gnu'}
FORMATS = ('tar.gz', 'tar.xz', 'tar.bz2')
RECORD = '.prebuilt.json'
MARKER = '.archive-sha256'
CLEAN_ENVIRONMENT = common.CLEAN_ENVIRONMENT + ('LD_LIBRARY_PATH', 'LD_PRELOAD', 'SDKROOT', 'CPLUS_INCLUDE_PATH',
                                                'OBJC_INCLUDE_PATH', 'LIBRARY_PATH', 'COMPILER_PATH')


def fail(message):
    raise SystemExit(message)


def detect_host():
    system = platform.system().lower()
    machine = HOST_ARCHITECTURES.get(platform.machine().lower())
    if machine is None:
        fail(f'unsupported host architecture: {platform.machine()}')
    return system, machine


def load_manifest(path):
    try:
        manifest = json.loads(Path(path).read_text())
    except (OSError, ValueError) as error:
        fail(f'cannot read prebuilt manifest {path}: {error}')
    if manifest.get('schema') != SCHEMA:
        fail(f'{path}: unsupported manifest schema {manifest.get("schema")!r}, expected {SCHEMA}')
    toolchains = manifest.get('toolchains')
    if not isinstance(toolchains, dict) or not toolchains:
        fail(f'{path}: no toolchains are declared')
    for name, toolchain in toolchains.items():
        for key in ('version', 'install_dir', 'required_binaries', 'artifacts'):
            if key not in toolchain:
                fail(f'{path}: toolchain {name} has no "{key}"')
        seen = set()
        for artifact in toolchain['artifacts']:
            for key in ('host_os', 'host_arch', 'targets', 'url', 'sha256', 'format'):
                if key not in artifact:
                    fail(f'{path}: an artifact of {name} has no "{key}"')
            if not re.fullmatch(r'[0-9a-f]{64}', artifact['sha256']):
                fail(f'{path}: {name} {artifact["host_arch"]} has an invalid sha256')
            if artifact['format'] not in FORMATS:
                fail(f'{path}: {name} uses the unsupported archive format {artifact["format"]}')
            if artifact['host_arch'] not in ELF_MACHINES:
                fail(f'{path}: {name} names the unknown host architecture {artifact["host_arch"]}')
            identity = (artifact['host_os'], artifact['host_arch'], artifact.get('triple', ''))
            if identity in seen:
                fail(f'{path}: {name} declares {identity} twice')
            seen.add(identity)
    return manifest


def select(manifest, name, host_os, host_arch, triple='', target=''):
    toolchains = manifest['toolchains']
    if name not in toolchains:
        fail(f'unknown prebuilt toolchain {name}; the manifest declares: {", ".join(sorted(toolchains))}')
    toolchain = toolchains[name]
    matching = [artifact for artifact in toolchain['artifacts']
                if artifact['host_os'] == host_os and artifact['host_arch'] == host_arch
                and (not triple or artifact.get('triple', '') == triple)]
    if not matching:
        offered = ', '.join(sorted({f'{a["host_os"]}-{a["host_arch"]}' + (f' ({a["triple"]})' if a.get('triple') else '')
                                    for a in toolchain['artifacts']}))
        wanted = f'{host_os}-{host_arch}' + (f' for {triple}' if triple else '')
        fail(f'{name} {toolchain["version"]} has no pinned prebuilt for host {wanted}; '
             f'the manifest provides: {offered}')
    artifact = matching[0]
    if target and target not in artifact['targets'] and triple != target:
        fail(f'{name} {toolchain["version"]} for host {host_os}-{host_arch} cannot target {target}; '
             f'it supports: {", ".join(artifact["targets"])}')
    return toolchain, artifact


def expand(template, toolchain, artifact):
    values = {'version': toolchain['version'], 'host': f'{artifact["host_os"]}-{artifact["host_arch"]}',
              'triple': artifact.get('triple', ''), 'host_arch': artifact['host_arch'], 'host_os': artifact['host_os']}
    return template.format(**values)


def install_path(toolchain, artifact, prebuilt_root):
    relative = expand(toolchain['install_dir'], toolchain, artifact)
    parts = Path(relative).parts
    if parts[:2] == ('out', 'prebuilt'):
        relative = str(Path(*parts[2:]))
    return Path(prebuilt_root) / relative


def installed(destination, artifact):
    marker = destination / MARKER
    return destination.is_dir() and marker.is_file() and marker.read_text().strip() == artifact['sha256']


def safe_members(archive):
    names = set()
    for member in archive.getmembers():
        parts = Path(member.name).parts
        if member.name.startswith('/') or '..' in parts:
            fail(f'unsafe archive member: {member.name}')
        if member.isdev() or member.isfifo():
            fail(f'special file in archive: {member.name}')
        names.add(parts[0] if parts else '')
    return names


def extract(archive_path, stage):
    with tarfile.open(archive_path, 'r:*') as bundle:
        tops = safe_members(bundle)
        try:
            bundle.extractall(stage, filter='data')
        except (tarfile.TarError, OSError) as error:
            fail(f'cannot extract {archive_path}: {error}')
    entries = list(Path(stage).iterdir())
    if len(entries) != 1 or not entries[0].is_dir():
        fail(f'{archive_path}: expected one top-level directory, found {sorted(tops)}')
    return entries[0]


def record_for(name, toolchain, artifact, tree):
    binaries = {}
    for binary in list(toolchain['required_binaries']) + list(toolchain.get('optional_binaries', [])):
        path = tree / 'bin' / binary
        if path.is_file():
            binaries[binary] = common.file_digest(path)
    return {'id': name, 'version': toolchain['version'], 'host': f'{artifact["host_os"]}-{artifact["host_arch"]}',
            'url': artifact['url'], 'archive_sha256': artifact['sha256'], 'binaries': binaries}


def install(arguments):
    manifest = load_manifest(arguments.manifest)
    host_os, host_arch = arguments.host_os or detect_host()[0], arguments.host_arch or detect_host()[1]
    toolchain, artifact = select(manifest, arguments.id, host_os, host_arch, arguments.triple, arguments.target)
    if arguments.version and arguments.version != toolchain['version']:
        fail(f'{arguments.id} is pinned to {toolchain["version"]}, not {arguments.version}; '
             'change the manifest deliberately to upgrade')
    destination = install_path(toolchain, artifact, arguments.prebuilt_root)
    if arguments.expect_dir and Path(arguments.expect_dir).resolve() != destination.resolve():
        fail(f'{arguments.id} installs to {destination}, but the build expects {arguments.expect_dir}; '
             'openwave_sdk cannot point elsewhere while openwave_llvm_mode is "prebuilt"')
    if destination.exists() and not installed(destination, artifact):
        fail(f'{destination} exists but is not the pinned {arguments.id} {toolchain["version"]} '
             f'({artifact["sha256"]}); move it away or remove it deliberately')
    if installed(destination, artifact):
        print(f'{arguments.id} {toolchain["version"]} present: {destination}')
        return destination
    cache = Path(arguments.cache)
    cache_name = expand(artifact.get('cache_name', Path(artifact['url']).name), toolchain, artifact)
    archive = cache / cache_name
    if not archive.is_file() or common.file_digest(archive) != artifact['sha256']:
        if arguments.offline or os.environ.get('OPENWAVE_PREBUILT_OFFLINE') == '1':
            fail(f'{arguments.id} {toolchain["version"]} for {host_os}-{host_arch} is not installed at {destination} '
                 f'and offline mode is set; place the archive from {artifact["url"]} at {archive}')
        print(f'downloading {artifact["url"]}')
        common.download(artifact['url'], archive, artifact['sha256'])
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent, prefix='.install.') as stage:
        tree = extract(archive, stage)
        record = record_for(arguments.id, toolchain, artifact, tree)
        (tree / RECORD).write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
        (tree / MARKER).write_text(artifact['sha256'] + '\n')
        os.replace(tree, destination)
    print(f'installed {arguments.id} {toolchain["version"]}: {destination}')
    return destination


def command_install(arguments):
    destination = install(arguments)
    if arguments.stamp:
        common.write_if_changed(arguments.stamp, f'{destination}\n')


def command_path(arguments):
    manifest = load_manifest(arguments.manifest)
    host_os, host_arch = arguments.host_os or detect_host()[0], arguments.host_arch or detect_host()[1]
    toolchain = manifest['toolchains'].get(arguments.id)
    if toolchain is None:
        fail(f'unknown prebuilt toolchain {arguments.id}')
    candidates = [artifact for artifact in toolchain['artifacts']
                  if artifact['host_os'] == host_os and artifact['host_arch'] == host_arch
                  and (not arguments.triple or artifact.get('triple', '') == arguments.triple)]
    artifact = candidates[0] if candidates else {'host_os': host_os, 'host_arch': host_arch, 'triple': arguments.triple}
    print(install_path(toolchain, artifact, arguments.prebuilt_root))


def elf_machine(path):
    with open(path, 'rb') as stream:
        header = stream.read(20)
    if len(header) < 20 or header[:4] != b'\x7fELF':
        return None
    return struct.unpack('<H', header[18:20])[0]


def clean_environment(directory):
    environment = {key: value for key, value in os.environ.items() if key not in CLEAN_ENVIRONMENT}
    environment['PATH'] = f'{directory}/bin:/usr/bin:/bin'
    environment['LC_ALL'] = 'C'
    return environment


def verify_kernel(arguments):
    manifest = load_manifest(arguments.manifest)
    host_os, host_arch = arguments.host_os or detect_host()[0], arguments.host_arch or detect_host()[1]
    toolchain, artifact = select(manifest, arguments.id, host_os, host_arch)
    directory = Path(arguments.dir).resolve() if arguments.dir else install_path(toolchain, artifact, arguments.prebuilt_root).resolve()
    problems = []
    if not directory.is_dir():
        fail(f'{arguments.id} {toolchain["version"]} is not installed at {directory}; run the prebuilt install target')
    marker = directory / MARKER
    if not marker.is_file() or marker.read_text().strip() != artifact['sha256']:
        problems.append(f'{directory} is not the pinned {arguments.id} {toolchain["version"]} '
                        f'(archive digest {artifact["sha256"]})')
    forbidden = [Path(item).resolve() for item in arguments.forbid if item]
    for item in forbidden:
        if directory == item or item in directory.parents or directory in item.parents:
            problems.append(f'{directory} overlaps the userspace toolchain path {item}')
    missing = [name for name in toolchain['required_binaries'] if not (directory / 'bin' / name).is_file()]
    if missing:
        problems.append(f'required tools missing from {directory}/bin: {", ".join(missing)}')
    record_path = directory / RECORD
    record = {}
    if record_path.is_file():
        record = json.loads(record_path.read_text())
    else:
        problems.append(f'{record_path} is missing; reinstall the toolchain')
    for name, digest in record.get('binaries', {}).items():
        path = directory / 'bin' / name
        if not path.is_file() or common.file_digest(path) != digest:
            problems.append(f'{path} does not match the digest recorded at installation')
    for name in toolchain['required_binaries']:
        path = directory / 'bin' / name
        if path.is_file() and Path(os.path.realpath(path)).parent != (directory / 'bin').resolve() \
                and directory not in Path(os.path.realpath(path)).parents:
            problems.append(f'{path} resolves outside {directory}')
    lines = [f'{arguments.id} {toolchain["version"]}', f'host {host_os}-{host_arch}',
             f'archive {artifact["sha256"]}']
    clang = directory / 'bin' / 'clang'
    if clang.is_file():
        machine = elf_machine(clang)
        if machine != ELF_MACHINES[host_arch]:
            problems.append(f'{clang} is not a {host_arch} executable (ELF machine {machine})')
        else:
            environment = clean_environment(directory)
            code, version, error = common.capture([clang, '--version'], env=environment)
            first = version.splitlines()[0] if version else ''
            if code or toolchain['version'] not in first:
                problems.append(f'{clang} reports "{first or error}", expected version {toolchain["version"]}')
            lines.append(first)
            code, resource, _ = common.capture([clang, '-print-resource-dir'], env=environment)
            if code or directory not in Path(resource).resolve().parents:
                problems.append(f'{clang} uses the resource directory {resource}, outside {directory}')
            code, effective, _ = common.capture([clang, '-print-effective-triple'], env=environment)
            if code or 'openwave' in effective:
                problems.append(f'{clang} defaults to the OpenWave triple {effective}')
            code, backends, _ = common.capture([clang, '--print-targets'], env=environment)
            registered = {line.split()[0] for line in backends.splitlines() if ' - ' in line}
            for architecture in artifact['targets']:
                wanted = BACKEND_NAMES[architecture]
                if wanted not in registered:
                    problems.append(f'{clang} was built without the {wanted} backend '
                                    f'(registered: {", ".join(sorted(registered))})')
                    continue
                run = subprocess.run([str(clang), f'--target={TARGET_TRIPLES[architecture]}', '-nostdinc', '-x', 'c',
                                      '-c', '-', '-o', os.devnull], input='int kernel_llvm_probe;\n',
                                     capture_output=True, text=True, env=environment)
                if run.returncode:
                    problems.append(f'{clang} cannot generate {architecture} code: {run.stderr.strip()[:200]}')
            lines.append('backends ' + ' '.join(sorted(registered)))
    lld = directory / 'bin' / 'ld.lld'
    if lld.is_file():
        code, version, error = common.capture([lld, '--version'], env=clean_environment(directory))
        if code:
            problems.append(f'{lld} does not run: {error}')
        else:
            lines.append(version.splitlines()[0])
    if problems:
        fail('kernel-llvm verification failed:\n  ' + '\n  '.join(problems))
    tracked = [directory / 'bin' / name for name in toolchain['required_binaries']]
    for path in tracked:
        lines.append(f'{path.name} {record["binaries"][path.name]}')
    changed = common.write_if_changed(arguments.stamp, '\n'.join(lines) + '\n')
    common.write_depfile(arguments.depfile, arguments.stamp, tracked + [directory / MARKER, record_path])
    print(f'{arguments.id} {toolchain["version"]}: {"verified" if changed else "unchanged"}')


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)

    def common_arguments(command):
        command.add_argument('--manifest', required=True)
        command.add_argument('--id', required=True)
        command.add_argument('--prebuilt-root', required=True)
        command.add_argument('--host-os', default='')
        command.add_argument('--host-arch', default='')

    install_command = commands.add_parser('install')
    common_arguments(install_command)
    install_command.add_argument('--cache', required=True)
    install_command.add_argument('--triple', default='')
    install_command.add_argument('--target', default='')
    install_command.add_argument('--version', default='')
    install_command.add_argument('--expect-dir', default='')
    install_command.add_argument('--offline', action='store_true')
    install_command.add_argument('--stamp', default='')

    path_command = commands.add_parser('path')
    common_arguments(path_command)
    path_command.add_argument('--triple', default='')

    verify_command = commands.add_parser('verify-kernel')
    common_arguments(verify_command)
    verify_command.add_argument('--dir', default='')
    verify_command.add_argument('--forbid', action='append', default=[])
    verify_command.add_argument('--stamp', required=True)
    verify_command.add_argument('--depfile', required=True)

    arguments = parser.parse_args()
    {'install': command_install, 'path': command_path, 'verify-kernel': verify_kernel}[arguments.command](arguments)


if __name__ == '__main__':
    main()
