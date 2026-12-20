#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import external_build
import toolchain_tools as common

SCHEMA = 1
ARCHES = {
    'x86_64': {'kbuild': 'x86', 'image': 'bzImage', 'path': 'arch/x86/boot/bzImage',
               'magic_offset': 0x202, 'magic': b'HdrS'},
    'aarch64': {'kbuild': 'arm64', 'image': 'Image', 'path': 'arch/arm64/boot/Image',
                'magic_offset': 0x38, 'magic': b'ARMd'},
}
REQUIRED_BINARIES = ('clang', 'ld.lld', 'llvm-ar', 'llvm-nm', 'llvm-objcopy', 'llvm-objdump',
                     'llvm-readelf', 'llvm-strip')
HOST_TOOLS = ('make', 'bc', 'flex', 'bison', 'perl', 'openssl')
REQUIRED_FEATURES = ('SMP', 'UNIX', 'SYSVIPC', 'IPC_NS', 'USER_NS', 'PID_NS', 'NET_NS', 'CGROUPS',
                     'SECCOMP_FILTER', 'SECURITY_SELINUX', 'SECURITY_LANDLOCK', 'CFG80211',
                     'MAC80211', 'RFKILL', 'RT2800USB', 'INPUT_EVDEV', 'VIRTIO_INPUT', 'VIRTIO_NET',
                     'VIRTIO_PCI', 'SOUND', 'SND', 'SND_VIRTIO')
COMPRESSORS = {'KERNEL_GZIP': 'gzip', 'KERNEL_BZIP2': 'bzip2', 'KERNEL_LZMA': 'lzma',
               'KERNEL_XZ': 'xz', 'KERNEL_LZO': 'lzop', 'KERNEL_LZ4': 'lz4', 'KERNEL_ZSTD': 'zstd'}
SKIPPED_TOP_LEVEL = {'.git', 'Documentation', 'LICENSES', 'samples'}
COMPILER_SYMBOLS = ('CC_', 'CLANG_', 'AS_', 'LD_', 'LLD_', 'WARN_CONTEXT', 'NR_CPUS', 'GCC_')
SAFE_LOCALVERSION = re.compile(r'-[A-Za-z0-9._+-]+')
CONFIG_LINE = re.compile(r'CONFIG_(\w+)=(.*)')
UNSET_LINE = re.compile(r'# CONFIG_(\w+) is not set')


def fail(message):
    sys.exit(f'kernel: {message}')


def arch_of(arguments):
    if arguments.arch not in ARCHES:
        fail(f'unsupported architecture {arguments.arch!r}, supported: {", ".join(ARCHES)}')
    return ARCHES[arguments.arch]


def llvm_bin(arguments):
    if not arguments.llvm_dir:
        fail('--llvm-dir is required')
    directory = Path(arguments.llvm_dir).resolve() / 'bin'
    missing = [name for name in REQUIRED_BINARIES if not (directory / name).is_file()]
    if missing:
        fail(f'kernel-llvm at {directory} lacks: {", ".join(missing)}')
    return directory


def environment(arguments):
    bin_dir = llvm_bin(arguments)
    env = {
        'PATH': ':'.join([str(bin_dir), '/usr/local/sbin', '/usr/local/bin', '/usr/sbin',
                          '/usr/bin', '/sbin', '/bin']),
        'HOME': os.environ.get('HOME', '/'),
        'LC_ALL': 'C',
        'KBUILD_BUILD_USER': 'build',
        'KBUILD_BUILD_HOST': 'openwave',
        'KCONFIG_CONFIG': '.config',
    }
    if 'TMPDIR' in os.environ:
        env['TMPDIR'] = os.environ['TMPDIR']
    return env


def require_host_tools(extra=()):
    path = '/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin'
    missing = [name for name in tuple(HOST_TOOLS) + tuple(extra) if not shutil.which(name, path=path)]
    if missing:
        fail(f'host tools missing: {", ".join(missing)}')


def git_toplevel(source):
    code, output, _ = common.capture(['git', '-C', source, 'rev-parse', '--show-toplevel'])
    if code != 0:
        return None
    return Path(output).resolve()


def source_commit(source):
    if git_toplevel(source) != Path(source).resolve():
        return 'unversioned'
    code, output, _ = common.capture(['git', '-C', source, 'rev-parse', 'HEAD'])
    return output if code == 0 and re.fullmatch(r'[0-9a-f]{40}', output) else 'unversioned'


def compiler_identity(arguments):
    bin_dir = llvm_bin(arguments)
    code, output, error = common.capture([bin_dir / 'clang', '--version'], env=environment(arguments))
    if code != 0:
        fail(f'kernel-llvm clang does not run: {error}')
    marker = Path(arguments.llvm_dir) / '.archive-sha256'
    digest = marker.read_text().strip() if marker.is_file() else ''
    return output.splitlines()[0], digest


def input_digests(arguments):
    entries = {'config': common.file_digest(arguments.config)}
    for index, fragment in enumerate(arguments.fragment):
        entries[f'fragment{index}:{Path(fragment).name}'] = common.file_digest(fragment)
    for patch in arguments.patch:
        entries[f'patch:{Path(patch).name}'] = common.file_digest(patch)
    return entries


def identity(arguments):
    digest = hashlib.sha256()
    entries = input_digests(arguments)
    entries['source'] = source_commit(arguments.source)
    entries['arch'] = arguments.arch
    version, archive = compiler_identity(arguments)
    entries['compiler'] = f'{version}|{archive}'
    for key in sorted(entries):
        digest.update(f'{key}={entries[key]}\n'.encode())
    return digest.hexdigest()[:12]


def commit_id(arguments):
    if not arguments.commit_source:
        return None
    code, output, _ = common.capture(['git', '-C', arguments.commit_source, 'rev-parse', '--short=12', 'HEAD'])
    if code != 0 or not re.fullmatch(r'[0-9a-f]{12}', output):
        return None
    return output


def localversion(arguments):
    if arguments.localversion:
        if not SAFE_LOCALVERSION.fullmatch(arguments.localversion):
            fail(f'invalid --localversion {arguments.localversion!r}')
        return arguments.localversion
    commit = commit_id(arguments)
    if commit:
        return '-' + commit
    return '-' + identity(arguments)


def build_dir(arguments):
    if not arguments.build:
        fail('--build is required')
    return Path(arguments.build).resolve()


def kbuild(arguments, targets, extra=()):
    kb = arch_of(arguments)['kbuild']
    command = ['make', '-C', str(Path(arguments.source).resolve()), f'O={build_dir(arguments)}',
               f'ARCH={kb}', f'LLVM={llvm_bin(arguments)}/', f'LOCALVERSION={localversion(arguments)}',
               f'-j{arguments.jobs}']
    if arguments.verbose:
        command.append('V=1')
    return command + list(extra) + list(targets)


LOGGED_ENVIRONMENT = ('PATH', 'LC_ALL', 'KBUILD_BUILD_USER', 'KBUILD_BUILD_HOST', 'KCONFIG_CONFIG')


def command_header(arguments, command, step, env):
    lines = [f'# openwave kernel step: {step}', f'# cwd: {os.getcwd()}']
    lines += [f'# env: {name}={env[name]}' for name in LOGGED_ENVIRONMENT if name in env]
    lines.append('+ ' + ' '.join(shlex.quote(str(part)) for part in command))
    return '\n'.join(lines) + '\n'


def run_logged(arguments, command, step):
    log = Path(arguments.log) if arguments.log else None
    env = environment(arguments)
    header = command_header(arguments, command, step, env)
    handle = None
    if log:
        log.parent.mkdir(parents=True, exist_ok=True)
        handle = open(log, 'wb', buffering=0)
        handle.write(header.encode())
    if arguments.stream:
        sys.stdout.write(header.splitlines()[-1] + '\n')
        sys.stdout.flush()
    process = subprocess.Popen([str(part) for part in command], env=env, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    try:
        for line in process.stdout:
            if handle:
                handle.write(line)
            if arguments.stream:
                sys.stdout.buffer.write(line)
                sys.stdout.buffer.flush()
        status = process.wait()
    except BaseException:
        process.kill()
        process.wait()
        raise
    finally:
        process.stdout.close()
        if handle:
            handle.close()
    if status != 0:
        if log and log.is_file() and not arguments.stream:
            print('\n'.join(log.read_text(errors='replace').splitlines()[-60:]), file=sys.stderr)
        fail(f'{step} failed with status {status}' + (f', full log: {log}' if log else ''))


def capture_make(arguments, targets, extra=()):
    command = kbuild(arguments, targets, extra)
    code, output, error = common.capture(command, env=environment(arguments))
    if code != 0:
        fail(f'{" ".join(targets)} failed: {error or output}')
    return output


def parse_config(text):
    values = {}
    for line in text.splitlines():
        line = line.strip()
        match = CONFIG_LINE.fullmatch(line)
        if match:
            values[match.group(1)] = match.group(2)
            continue
        match = UNSET_LINE.fullmatch(line)
        if match:
            values[match.group(1)] = 'n'
    return values


def patch_files(patch):
    code, output, error = common.capture(['git', 'apply', '--numstat', patch])
    if code != 0:
        fail(f'cannot read patch {patch}: {error}')
    return {line.split('\t')[2] for line in output.splitlines() if line.count('\t') >= 2}


def check_patch_set(arguments):
    if not arguments.patch_dir:
        return
    present = {path.resolve() for path in Path(arguments.patch_dir).glob('*.patch')}
    declared = {Path(path).resolve() for path in arguments.patch}
    undeclared = sorted(path.name for path in present - declared)
    missing = sorted(path.name for path in declared - present)
    if undeclared:
        fail(f'patches in {arguments.patch_dir} are not declared in the build: {", ".join(undeclared)}')
    if missing:
        fail(f'declared patches do not exist: {", ".join(missing)}')


def command_patch(arguments):
    check_patch_set(arguments)
    source = str(Path(arguments.source).resolve())
    applied = []
    expected = set()
    for patch in arguments.patch:
        patch = str(Path(patch).resolve())
        expected |= patch_files(patch)
        reverse, _, _ = common.capture(['git', '-C', source, 'apply', '--reverse', '--check', patch])
        if reverse == 0:
            applied.append(Path(patch).name)
            continue
        code, _, error = common.capture(['git', '-C', source, 'apply', '--check', patch])
        if code != 0:
            fail(f'{Path(patch).name} does not apply to the kernel source: {error}')
        code, _, error = common.capture(['git', '-C', source, 'apply', patch])
        if code != 0:
            fail(f'{Path(patch).name} failed to apply: {error}')
    if git_toplevel(source) == Path(source):
        code, output, error = common.capture(['git', '-C', source, 'status', '--porcelain',
                                              '--untracked-files=no'])
        if code != 0:
            fail(f'cannot read the kernel source status: {error}')
        dirty = {line.split(None, 1)[1] for line in output.splitlines() if line.strip()}
        foreign = sorted(dirty - expected)
        if foreign:
            fail('the kernel source has changes that no declared patch explains: '
                 + ', '.join(foreign[:10]))
    record = {'schema': SCHEMA, 'source': source_commit(source),
              'patches': {Path(path).name: common.file_digest(path) for path in arguments.patch}}
    common.write_if_changed(arguments.stamp, json.dumps(record, indent=2, sort_keys=True) + '\n')
    print(f'kernel: {len(arguments.patch)} patch(es) in place ({len(applied)} already applied)')


def combined_config(arguments):
    text = Path(arguments.config).read_text()
    for fragment in arguments.fragment:
        if not text.endswith('\n'):
            text += '\n'
        text += Path(fragment).read_text()
    return text


def command_configure(arguments):
    arch = arch_of(arguments)
    llvm_bin(arguments)
    require_host_tools()
    build = build_dir(arguments)
    build.mkdir(parents=True, exist_ok=True)
    version, archive = compiler_identity(arguments)
    inputs = input_digests(arguments)
    inputs.update({'arch': arguments.arch, 'compiler': f'{version}|{archive}',
                   'localversion': localversion(arguments), 'source': source_commit(arguments.source)})
    state = build / 'openwave-config.json'
    config = build / '.config'
    previous = json.loads(state.read_text()) if state.is_file() else {}
    requested = combined_config(arguments)
    if not (config.is_file() and previous.get('inputs') == inputs):
        config.write_text(requested)
        run_logged(arguments, kbuild(arguments, ['olddefconfig']), 'olddefconfig')
        common.write_if_changed(state, json.dumps({'schema': SCHEMA, 'inputs': inputs},
                                                  indent=2, sort_keys=True) + '\n')
        refreshed = True
    else:
        refreshed = False
    result_text = config.read_text()
    result = parse_config(result_text)
    lines = set(result_text.splitlines())
    missing = [name for name in REQUIRED_FEATURES if f'CONFIG_{name}=y' not in lines]
    if missing:
        fail('missing required kernel feature(s): ' + ', '.join(f'CONFIG_{name}=y' for name in missing))
    for fragment in arguments.fragment:
        for line in Path(fragment).read_text().splitlines():
            if line.startswith('CONFIG_') and line not in lines:
                fail(f'kernel fragment option was not applied: {line}')
    if arguments.requirements:
        for line in Path(arguments.requirements).read_text().splitlines():
            if line.startswith('CONFIG_') and line not in lines:
                fail(f'missing kernel requirement: {line}')
    compressor = next((tool for key, tool in COMPRESSORS.items() if result.get(key) == 'y'), None)
    if compressor:
        require_host_tools([compressor])
    asked = parse_config(requested)
    dropped = [{'name': name, 'requested': value, 'result': result.get(name, 'absent')}
               for name, value in sorted(asked.items())
               if value != 'n' and result.get(name, 'n') != value]
    notable = [item['name'] for item in dropped
               if item['requested'] in ('y', 'm') and item['result'] in ('n', 'absent')
               and not item['name'].startswith(COMPILER_SYMBOLS)]
    report = {
        'schema': SCHEMA,
        'arch': arguments.arch,
        'kbuild_arch': arch['kbuild'],
        'compiler': version,
        'compiler_archive_sha256': archive,
        'localversion': inputs['localversion'],
        'identity': inputs['localversion'].lstrip('-'),
        'pahole': bool(shutil.which('pahole', path='/usr/local/bin:/usr/bin:/bin')),
        'compressor': compressor,
        'changed_by_olddefconfig': dropped,
        'inputs': inputs,
    }
    if arguments.report:
        common.write_if_changed(arguments.report, json.dumps(report, indent=2, sort_keys=True) + '\n')
    common.write_if_changed(arguments.stamp, json.dumps({'schema': SCHEMA, 'inputs': inputs},
                                                        indent=2, sort_keys=True) + '\n')
    summary = f'kernel: configured for {arguments.arch} with {version}'
    summary += ' (rewrote .config)' if refreshed else ' (config unchanged)'
    print(summary)
    if notable:
        print('kernel: requested but not enabled after olddefconfig: ' + ', '.join(notable[:12])
              + (' ...' if len(notable) > 12 else ''))


def source_inputs(arguments):
    root = Path(arguments.source).resolve()
    keep = arch_of(arguments)['kbuild']
    found = []
    for directory, names, files in os.walk(root):
        parts = Path(directory).relative_to(root).parts
        names[:] = [name for name in names if name != '.git']
        if not parts:
            names[:] = [name for name in names if name not in SKIPPED_TOP_LEVEL]
        elif parts == ('arch',):
            names[:] = [name for name in names if name == keep]
        elif parts == ('tools',):
            names[:] = [name for name in names if name != 'testing']
        for name in files:
            if name == '.git':
                continue
            path = Path(directory, name)
            if path.exists():
                found.append(str(path))
    found.sort()
    return found


def write_source_depfile(arguments):
    if not arguments.depfile:
        return
    inputs = [path for path in source_inputs(arguments) if external_build.depfile_safe(path)]
    inputs += [str(Path(path).resolve()) for path in [arguments.config] + list(arguments.fragment)
               + list(arguments.patch)]
    escaped = ' '.join(external_build.escape_depfile(path) for path in inputs)
    common.write_if_changed(arguments.depfile, f'{arguments.stamp}: {escaped}\n')


def read_release(arguments):
    release = capture_make(arguments, ['kernelrelease'], ['-s', '--no-print-directory']).strip()
    recorded = build_dir(arguments) / 'include/config/kernel.release'
    if not recorded.is_file() or recorded.read_text().strip() != release:
        fail(f'kernel release {release!r} does not match {recorded}')
    config = parse_config((build_dir(arguments) / '.config').read_text())
    suffix = config.get('LOCALVERSION', '').strip('"') + localversion(arguments)
    if not release.endswith(suffix):
        fail(f'unexpected kernel release {release!r}, expected it to end with {suffix!r}')
    return release


def check_image(arguments, image):
    arch = arch_of(arguments)
    if not image.is_file() or image.stat().st_size == 0:
        fail(f'kernel image was not produced: {image}')
    with open(image, 'rb') as stream:
        stream.seek(arch['magic_offset'])
        magic = stream.read(len(arch['magic']))
    if magic != arch['magic']:
        fail(f'{image.name} does not look like a {arguments.arch} boot image')


def command_build(arguments):
    arch = arch_of(arguments)
    build = build_dir(arguments)
    if not (build / '.config').is_file():
        fail('no .config in the build directory, run configure first')
    run_logged(arguments, kbuild(arguments, [arch['image']]), arch['image'])
    release = read_release(arguments)
    image = build / arch['path']
    check_image(arguments, image)
    record = {
        'schema': SCHEMA,
        'arch': arguments.arch,
        'release': release,
        'image': arch['path'],
        'image_sha256': common.file_digest(image),
        'image_bytes': image.stat().st_size,
        'compiler': compiler_identity(arguments)[0],
        'config_sha256': common.file_digest(build / '.config'),
    }
    common.write_if_changed(build / 'openwave-kernel.json', json.dumps(record, indent=2, sort_keys=True) + '\n')
    common.write_if_changed(arguments.stamp, json.dumps(record, indent=2, sort_keys=True) + '\n')
    write_source_depfile(arguments)
    print(f'kernel: built {release} ({arch["image"]}, {record["image_bytes"]} bytes, '
          f'sha256 {record["image_sha256"][:12]})')


def command_modules(arguments):
    build = build_dir(arguments)
    if not arguments.modules_dir:
        fail('--modules-dir is required')
    require_host_tools(['depmod'])
    run_logged(arguments, kbuild(arguments, ['modules']), 'modules')
    release = read_release(arguments)
    target = Path(arguments.modules_dir).resolve()
    target.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=target.name + '.', dir=target.parent))
    try:
        extra = [f'INSTALL_MOD_PATH={staging}', 'INSTALL_MOD_STRIP=1']
        run_logged(arguments, kbuild(arguments, ['modules_install'], extra), 'modules_install')
        tree = staging / 'lib/modules' / release
        if not (tree / 'modules.dep').is_file():
            fail(f'modules_install produced no modules.dep for {release}')
        for link in ('build', 'source'):
            path = tree / link
            if path.is_symlink():
                path.unlink()
        count = sum(1 for path in tree.rglob('*') if re.search(r'\.ko(\.[a-z0-9]+)?$', path.name))
        if target.exists():
            shutil.rmtree(target)
        os.replace(staging, target)
    except BaseException:
        shutil.rmtree(staging, ignore_errors=True)
        raise
    record = {'schema': SCHEMA, 'release': release, 'modules': count,
              'path': str(Path('lib/modules') / release)}
    common.write_if_changed(arguments.stamp, json.dumps(record, indent=2, sort_keys=True) + '\n')
    write_source_depfile(arguments)
    print(f'kernel: installed {count} module(s) for {release}')


def command_install(arguments):
    arch = arch_of(arguments)
    build = build_dir(arguments)
    if not arguments.install_dir:
        fail('--install-dir is required')
    release = read_release(arguments)
    image = build / arch['path']
    check_image(arguments, image)
    target = Path(arguments.install_dir).resolve()
    target.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=target.name + '.', dir=target.parent))
    try:
        names = {}
        for source, name in ((image, arch['image']), (build / 'System.map', 'System.map'),
                             (build / '.config', 'config')):
            if not source.is_file():
                fail(f'missing kernel artifact: {source}')
            shutil.copyfile(source, staging / name)
            os.chmod(staging / name, 0o644)
            names[name] = common.file_digest(staging / name)
        (staging / 'kernel.release').write_text(release + '\n')
        os.chmod(staging / 'kernel.release', 0o644)
        names['kernel.release'] = common.file_digest(staging / 'kernel.release')
        manifest = {'schema': SCHEMA, 'arch': arguments.arch, 'release': release,
                    'compiler': compiler_identity(arguments)[0], 'files': names}
        (staging / 'manifest.json').write_text(json.dumps(manifest, indent=2, sort_keys=True) + '\n')
        os.chmod(staging / 'manifest.json', 0o644)
        os.chmod(staging, 0o755)
        if target.exists():
            shutil.rmtree(target)
        os.replace(staging, target)
    except BaseException:
        shutil.rmtree(staging, ignore_errors=True)
        raise
    common.write_if_changed(arguments.stamp, json.dumps(manifest, indent=2, sort_keys=True) + '\n')
    print(f'kernel: installed {release} to {target}')


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    for name, handler in (('patch', command_patch), ('configure', command_configure),
                          ('build', command_build), ('modules', command_modules),
                          ('install', command_install)):
        sub = commands.add_parser(name)
        sub.set_defaults(handler=handler)
        sub.add_argument('--source', required=True)
        sub.add_argument('--build')
        sub.add_argument('--arch', required=True)
        sub.add_argument('--llvm-dir')
        sub.add_argument('--jobs', type=int, default=4)
        sub.add_argument('--config')
        sub.add_argument('--fragment', action='append', default=[])
        sub.add_argument('--patch', action='append', default=[])
        sub.add_argument('--patch-dir')
        sub.add_argument('--localversion', default='')
        sub.add_argument('--commit-source', default='')
        sub.add_argument('--requirements')
        sub.add_argument('--report')
        sub.add_argument('--modules-dir')
        sub.add_argument('--install-dir')
        sub.add_argument('--log')
        sub.add_argument('--stream', action='store_true')
        sub.add_argument('--verbose', action='store_true')
        sub.add_argument('--stamp', required=True)
        sub.add_argument('--depfile')
    arguments = parser.parse_args()
    if arguments.command in ('configure', 'build', 'modules', 'install'):
        arch_of(arguments)
    arguments.handler(arguments)


if __name__ == '__main__':
    main()
