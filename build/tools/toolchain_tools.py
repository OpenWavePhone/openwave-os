#!/usr/bin/env python3
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

REQUIRED_BINARIES = ('clang', 'clang++', 'ld.lld', 'llvm-ar', 'llvm-nm', 'llvm-ranlib',
                     'llvm-strip', 'llvm-objcopy', 'llvm-readelf', 'llvm-objdump')
RUNTIME_FILES = ('libclang_rt.builtins.a', 'clang_rt.crtbegin.o', 'clang_rt.crtend.o')
CLEAN_ENVIRONMENT = ('CC', 'CXX', 'AR', 'AS', 'LD', 'NM', 'RANLIB', 'STRIP', 'CFLAGS', 'CXXFLAGS',
                     'CPPFLAGS', 'LDFLAGS', 'CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH',
                     'CMAKE_TOOLCHAIN_FILE', 'CMAKE_PREFIX_PATH', 'PKG_CONFIG_PATH',
                     'PKG_CONFIG_SYSROOT_DIR', 'PKG_CONFIG_LIBDIR', 'LLVM')


def write_if_changed(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    partial = path.with_name(path.name + '.partial')
    partial.write_text(text)
    os.replace(partial, path)
    return True


def capture(command, **options):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True,
                            **options)
    return result.returncode, result.stdout.strip(), result.stderr.strip()


def file_digest(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def source_files(root):
    for directory, names, files in os.walk(root):
        names[:] = [name for name in names if name != '.git']
        for name in files:
            yield Path(directory, name)


def write_depfile(path, stamp, dependencies):
    escaped = ' '.join(str(item).replace(' ', '\\ ') for item in dependencies)
    write_if_changed(path, f'{stamp}: {escaped}\n')


def verify_sdk(arguments):
    sdk = Path(arguments.sdk)
    missing = [name for name in REQUIRED_BINARIES if not (sdk / 'bin' / name).is_file()]
    if missing:
        raise SystemExit(f'compiler tools missing from {sdk}/bin: {", ".join(missing)}. '
                         'Set openwave_llvm_mode to "prebuilt" or "source".')
    clang = sdk / 'bin' / 'clang'
    code, version, _ = capture([clang, '--version'])
    if code:
        raise SystemExit(f'{clang} does not run')
    code, effective, _ = capture([clang, f'--target={arguments.triple}', '-print-effective-triple'])
    if code or effective != arguments.triple:
        raise SystemExit(f'{clang} does not know the target {arguments.triple} '
                         f'(reported {effective or "nothing"}); the OpenWave LLVM patch is missing')
    arch = arguments.triple.split('-')[0]
    code, targets, _ = capture([clang, '--print-targets'])
    registered = {line.split()[0] for line in targets.splitlines() if ' - ' in line}
    wanted = {'x86_64': 'x86-64', 'aarch64': 'aarch64'}[arch]
    if wanted not in registered:
        raise SystemExit(f'{clang} was built without the {wanted} backend '
                         f'(registered: {", ".join(sorted(registered))})')
    code, resource, _ = capture([clang, '-print-resource-dir'])
    if arguments.resource_dir and Path(resource).resolve() != Path(arguments.resource_dir).resolve():
        raise SystemExit(f'{clang} uses the resource directory {resource}, not {arguments.resource_dir}; '
                         'set openwave_clang_version')
    runtime_dir = Path(resource) / 'lib' / arguments.triple
    runtimes = {name: (runtime_dir / name).is_file() for name in RUNTIME_FILES}
    sysroot = Path(arguments.sysroot)
    lines = [version.splitlines()[0], f'triple {effective}',
             'backends ' + ' '.join(sorted(registered)),
             'runtimes ' + ' '.join(f'{name}={"present" if found else "missing"}'
                                    for name, found in runtimes.items()),
             f'sysroot {"present" if (sysroot / "usr/include").is_dir() else "missing"} {sysroot}']
    tracked = [sdk / 'bin' / name for name in ('clang', 'ld.lld', 'llvm-ar')]
    for path in tracked:
        status = path.stat()
        lines.append(f'{path.name} {status.st_size} {int(status.st_mtime)}')
    changed = write_if_changed(arguments.stamp, '\n'.join(lines) + '\n')
    write_depfile(arguments.depfile, arguments.stamp, tracked)
    print(f'{version.splitlines()[0]}: {"verified" if changed else "unchanged"}')


LOADERS = {'x86_64': '/lib64/ld-linux-x86-64.so.2', 'aarch64': '/lib/ld-linux-aarch64.so.1'}
SMOKE_C = '#include <stdio.h>\nint main(void) { puts("openwave"); return 0; }\n'
SMOKE_CXX = ('#include <iostream>\n#include <stdexcept>\n'
             'int main() { try { throw std::runtime_error("x"); } catch (const std::exception &) {}\n'
             'std::cout << "openwave" << std::endl; return 0; }\n')


def verify_sysroot(arguments):
    sdk = Path(arguments.sdk)
    sysroot = Path(arguments.sysroot)
    arch = arguments.triple.split('-')[0]
    libs = [sysroot / 'usr/lib64', sysroot / 'lib64', sysroot / 'usr/lib']
    required = [sysroot / 'usr/include/stdio.h', sysroot / 'usr/include/features.h',
                sysroot / 'usr/include/linux/errno.h', sysroot / 'usr/include/c++/v1/__config_site']
    missing = [str(path) for path in required if not path.is_file()]
    for name in ('libc.so.6', 'crt1.o', 'crti.o', 'crtn.o', 'libm.so.6'):
        if not any((directory / name).exists() for directory in libs[:2]):
            missing.append(f'{name} in {libs[0]} or {libs[1]}')
    for name in ('libc++.so', 'libc++abi.so', 'libunwind.so'):
        if not (libs[2] / name).exists():
            missing.append(str(libs[2] / name))
    if missing:
        raise SystemExit('sysroot is incomplete, missing:\n  ' + '\n  '.join(missing))
    stubs = sysroot / 'usr/include/gnu/stubs.h'
    if not stubs.is_file() or 'placeholder' in stubs.read_text().lower():
        raise SystemExit(f'{stubs} is missing or still a bootstrap placeholder')
    work = Path(arguments.work)
    work.mkdir(parents=True, exist_ok=True)
    lines = []
    for language, compiler, source, text in (('c', 'clang', 'smoke.c', SMOKE_C),
                                             ('c++', 'clang++', 'smoke.cc', SMOKE_CXX)):
        (work / source).write_text(text)
        output = work / (source + '.out')
        output.unlink(missing_ok=True)
        code, _, error = capture([sdk / 'bin' / compiler, f'--target={arguments.triple}',
                                  f'--sysroot={sysroot}', work / source, '-o', output])
        if code:
            raise SystemExit(f'{language} smoke test failed to compile and link:\n{error}')
        code, header, _ = capture([sdk / 'bin' / 'llvm-readelf', '-l', output])
        loader = LOADERS[arch]
        if loader not in header:
            raise SystemExit(f'{language} smoke binary does not request {loader}')
        lines.append(f'{language} smoke test links; interpreter {loader}')
    tracked = [sysroot / 'usr/include/stdio.h', stubs, libs[2] / 'libc++.so']
    for name in ('libc.so.6',):
        for directory in libs[:2]:
            if (directory / name).exists():
                tracked.append(directory / name)
                break
    for path in tracked:
        status = path.stat()
        lines.append(f'{path.relative_to(sysroot)} {status.st_size} {int(status.st_mtime)}')
    changed = write_if_changed(arguments.stamp, '\n'.join(lines) + '\n')
    write_depfile(arguments.depfile, arguments.stamp, tracked)
    print(f'sysroot {sysroot}: {"verified" if changed else "unchanged"}')


def check_provides(arguments):
    sysroot = Path(arguments.sysroot)
    missing = [item for item in arguments.provides if not (sysroot / item).exists()]
    if missing:
        raise SystemExit(f'{sysroot} does not provide: ' + ', '.join(missing))
    write_if_changed(arguments.stamp, '\n'.join(sorted(arguments.provides)) + '\n')
    print(f'sysroot provides {len(arguments.provides)} expected paths')


def download(url, destination, digest):
    destination.parent.mkdir(parents=True, exist_ok=True)
    partial = destination.with_name(destination.name + '.partial')
    with urllib.request.urlopen(url) as response, open(partial, 'wb') as stream:
        shutil.copyfileobj(response, stream)
    if file_digest(partial) != digest:
        partial.unlink()
        raise SystemExit(f'SHA-256 mismatch for {url}')
    os.replace(partial, destination)


def install_prebuilt(arguments):
    sdk = Path(arguments.sdk)
    marker = sdk / '.archive-sha256'
    if sdk.is_dir():
        if marker.is_file() and marker.read_text().strip() == arguments.sha256:
            print(f'prebuilt SDK present: {sdk}')
            return
        raise SystemExit(f'{sdk} exists but is not the pinned prebuilt SDK ({arguments.sha256})')
    archive = Path(arguments.cache) / f'openwave-sdk-{arguments.tag}-{arguments.triple}.tar.gz'
    if not archive.is_file() or file_digest(archive) != arguments.sha256:
        download(arguments.url, archive, arguments.sha256)
    sdk.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=sdk.parent, prefix='.install.') as stage:
        with tarfile.open(archive) as bundle:
            bundle.extractall(stage, filter='data')
        tree = Path(stage) / f'openwave-sdk-{arguments.triple}'
        (tree / '.archive-sha256').write_text(arguments.sha256 + '\n')
        os.replace(tree, sdk)
    print(f'installed prebuilt SDK: {sdk}')


def apply_llvm_patch(arguments):
    source = Path(arguments.source)
    patch = Path(arguments.patch)
    if not (source / '.git').exists():
        raise SystemExit(f'{source} is not a git checkout; run: git submodule update --init llvm-project')
    if capture(['git', '-C', source, 'apply', '--reverse', '--check', patch])[0] == 0:
        state = 'already applied'
    else:
        code, _, error = capture(['git', '-C', source, 'apply', '--check', patch])
        if code:
            raise SystemExit(f'OpenWave LLVM patch conflicts with {source}; nothing was changed\n{error}')
        if arguments.check_only:
            raise SystemExit(f'OpenWave LLVM patch is not applied to {source} (openwave_llvm_apply_patch is false)')
        code, _, error = capture(['git', '-C', source, 'apply', '--whitespace=nowarn', patch])
        if code:
            raise SystemExit(error)
        state = 'applied'
    write_if_changed(arguments.stamp, file_digest(patch) + '\n')
    print(f'OpenWave LLVM patch {state}')


def run_logged(command, log, env):
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, 'ab') as stream:
        stream.write(('+ ' + ' '.join(str(part) for part in command) + '\n').encode())
        stream.flush()
        result = subprocess.run([str(part) for part in command], env=env, stdout=stream,
                                stderr=subprocess.STDOUT)
    if result.returncode:
        tail = log.read_bytes().decode(errors='replace').splitlines()[-40:]
        sys.stderr.write('\n'.join(tail) + '\n')
        raise SystemExit(f'{command[0]} failed ({result.returncode}); full log: {log}')


def build_llvm(arguments):
    source = Path(arguments.source)
    build = Path(arguments.build_dir)
    env = {key: value for key, value in os.environ.items() if key not in CLEAN_ENVIRONMENT}
    log = build / 'openwave-gn.log'
    if not (build / 'CMakeCache.txt').is_file():
        run_logged(['cmake', '-S', source / 'llvm', '-B', build, '-G', 'Ninja',
                    f'-DCMAKE_INSTALL_PREFIX={arguments.sdk}', '-DCMAKE_BUILD_TYPE=Release',
                    '-DLLVM_ENABLE_PROJECTS=clang;lld',
                    f'-DLLVM_TARGETS_TO_BUILD={arguments.targets}',
                    '-DLLVM_PARALLEL_LINK_JOBS=1', '-DLLVM_INCLUDE_TESTS=OFF',
                    '-DLLVM_BUILD_TESTS=OFF', f'-DCMAKE_C_COMPILER={arguments.host_cc}',
                    f'-DCMAKE_CXX_COMPILER={arguments.host_cxx}'], log, env)
    if arguments.configure_only:
        print(f'LLVM configured: {build}')
        return
    run_logged(['cmake', '--build', build, '--parallel', str(arguments.jobs)], log, env)
    run_logged(['cmake', '--install', build], log, env)
    clang = Path(arguments.sdk) / 'bin' / 'clang'
    status = clang.stat()
    write_if_changed(arguments.stamp, f'{status.st_size} {int(status.st_mtime)}\n')
    write_depfile(arguments.depfile, arguments.stamp, source_files(source))
    print(f'LLVM installed: {arguments.sdk}')


def write_cross_files(arguments):
    sdk = Path(arguments.sdk)
    sysroot = Path(arguments.sysroot)
    arch = arguments.triple.split('-')[0]
    template = Path(arguments.template).read_text()
    lines = []
    for line in template.replace('@TRIPLE@', arguments.triple).replace('@PROCESSOR@', arch).splitlines():
        if line.startswith('get_filename_component(OPENWAVE_SDK '):
            line = f'set(OPENWAVE_SDK "{sdk}")'
        elif line.startswith('set(CMAKE_SYSROOT '):
            line = f'set(CMAKE_SYSROOT "{sysroot}")'
        lines.append(line)
    cmake = write_if_changed(arguments.cmake_file, '\n'.join(lines) + '\n')
    quote = lambda value: repr(str(value))
    ini = ['[binaries]']
    for key, program in (('c', 'clang'), ('cpp', 'clang++')):
        ini.append(f"{key} = [{quote(sdk / 'bin' / program)}, {quote('--target=' + arguments.triple)}, "
                   f"{quote('--sysroot=' + str(sysroot))}]")
    for key, program in (('ar', 'llvm-ar'), ('strip', 'llvm-strip'), ('nm', 'llvm-nm'),
                         ('objcopy', 'llvm-objcopy'), ('readelf', 'llvm-readelf'), ('ld', 'ld.lld')):
        ini.append(f"{key} = {quote(sdk / 'bin' / program)}")
    pkgconfig = ', '.join(quote(sysroot / name)
                          for name in ('usr/lib64/pkgconfig', 'usr/lib/pkgconfig', 'usr/share/pkgconfig'))
    ini += ["pkg-config = 'pkg-config'", '', '[host_machine]', "system = 'linux'",
            f'cpu_family = {quote(arch)}', f'cpu = {quote(arch)}', "endian = 'little'", '',
            '[properties]', f'sys_root = {quote(sysroot)}', f'pkg_config_libdir = [{pkgconfig}]',
            'needs_exe_wrapper = true', '', '[built-in options]', 'pkg_config_path = []', '']
    meson = write_if_changed(arguments.meson_file, '\n'.join(ini))
    write_depfile(arguments.depfile, arguments.stamp, [arguments.template])
    write_if_changed(arguments.stamp, f'{arguments.triple} {sdk} {sysroot}\n')
    print(f'cross files: cmake {"written" if cmake else "unchanged"}, '
          f'meson {"written" if meson else "unchanged"}')


def check_host_tools(arguments):
    lines = []
    missing = []
    for group, names in (('required', arguments.required), ('optional', arguments.optional)):
        for name in names:
            path = shutil.which(name)
            if not path:
                lines.append(f'{group} {name} missing')
                if group == 'required':
                    missing.append(name)
                continue
            code, output, error = capture([path, '--version'], timeout=20)
            text = output if code == 0 else ''
            first = text.splitlines()[0] if text else ''
            lines.append(f'{group} {name} {path} {first}')
    if missing:
        raise SystemExit('required host tools missing: ' + ', '.join(missing))
    changed = write_if_changed(arguments.stamp, '\n'.join(lines) + '\n')
    absent = [line.split()[1] for line in lines if line.endswith(' missing')]
    print(f'host tools {"checked" if changed else "unchanged"}' +
          (f'; optional missing: {", ".join(absent)}' if absent else ''))


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)

    verify = commands.add_parser('verify')
    verify.add_argument('--sdk', required=True)
    verify.add_argument('--triple', required=True)
    verify.add_argument('--sysroot', required=True)
    verify.add_argument('--stamp', required=True)
    verify.add_argument('--depfile', required=True)
    verify.add_argument('--resource-dir', default='')

    sysroot = commands.add_parser('verify-sysroot')
    sysroot.add_argument('--sdk', required=True)
    sysroot.add_argument('--sysroot', required=True)
    sysroot.add_argument('--triple', required=True)
    sysroot.add_argument('--stamp', required=True)
    sysroot.add_argument('--depfile', required=True)
    sysroot.add_argument('--work', required=True)

    provides = commands.add_parser('provides')
    provides.add_argument('--sysroot', required=True)
    provides.add_argument('--provides', action='append', default=[])
    provides.add_argument('--stamp', required=True)

    prebuilt = commands.add_parser('prebuilt')
    prebuilt.add_argument('--sdk', required=True)
    prebuilt.add_argument('--triple', required=True)
    prebuilt.add_argument('--tag', required=True)
    prebuilt.add_argument('--url', required=True)
    prebuilt.add_argument('--sha256', required=True)
    prebuilt.add_argument('--cache', required=True)

    patch = commands.add_parser('patch')
    patch.add_argument('--source', required=True)
    patch.add_argument('--patch', required=True)
    patch.add_argument('--stamp', required=True)
    patch.add_argument('--check-only', action='store_true')

    build = commands.add_parser('build-llvm')
    build.add_argument('--source', required=True)
    build.add_argument('--build-dir', required=True)
    build.add_argument('--sdk', required=True)
    build.add_argument('--targets', default='X86')
    build.add_argument('--host-cc', default='/usr/bin/cc')
    build.add_argument('--host-cxx', default='/usr/bin/c++')
    build.add_argument('--jobs', type=int, default=4)
    build.add_argument('--configure-only', action='store_true')
    build.add_argument('--stamp', default='')
    build.add_argument('--depfile', default='')

    cross = commands.add_parser('cross-files')
    cross.add_argument('--sdk', required=True)
    cross.add_argument('--sysroot', required=True)
    cross.add_argument('--triple', required=True)
    cross.add_argument('--template', required=True)
    cross.add_argument('--cmake-file', required=True)
    cross.add_argument('--meson-file', required=True)
    cross.add_argument('--stamp', required=True)
    cross.add_argument('--depfile', required=True)

    host = commands.add_parser('host-tools')
    host.add_argument('--required', nargs='*', default=[])
    host.add_argument('--optional', nargs='*', default=[])
    host.add_argument('--stamp', required=True)

    arguments = parser.parse_args()
    {'verify': verify_sdk, 'verify-sysroot': verify_sysroot, 'provides': check_provides, 'prebuilt': install_prebuilt, 'patch': apply_llvm_patch,
     'build-llvm': build_llvm, 'cross-files': write_cross_files,
     'host-tools': check_host_tools}[arguments.command](arguments)


if __name__ == '__main__':
    main()
