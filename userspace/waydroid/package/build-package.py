#!/usr/bin/env python3
import argparse
import gzip
import html
import json
import os
import re
import shlex
import shutil
import stat
import subprocess
import sys
import textwrap
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PREFIX = '/Applications/org.openwave.androidsupport'
NAME = 'org.openwave.androidsupport'
WAYDROID_COMMIT = '5b7e2e71be3f6bfaaaab3b461251dacaf1ce4991'
PRIVATE_LIBRARIES = ('liblxc.so', 'libseccomp.so', 'libglibutil.so', 'libgbinder.so')
LICENSES = (
    ('Waydroid', 'GPL-3.0', 'third_party/waydroid/LICENSE'),
    ('LXC', 'LGPL-2.1', 'third_party/lxc-6.0.6/LICENSE.LGPL2.1'),
    ('LXC tools', 'GPL-2.0', 'third_party/lxc-6.0.6/LICENSE.GPL2'),
    ('libseccomp', 'LGPL-2.1', 'third_party/libseccomp-2.6.1/LICENSE'),
    ('libglibutil', 'BSD-3-Clause', 'third_party/libglibutil/LICENSE'),
    ('libgbinder', 'BSD-3-Clause', 'third_party/libgbinder/LICENSE'),
    ('gbinder-python', 'GPL-3.0', 'third_party/gbinder-python/LICENSE'),
    ('dnsmasq', 'GPL-2.0', 'third_party/dnsmasq-2.93/COPYING'),
)


def run(command, env, cwd=None, log=None):
    printable = ' '.join(shlex.quote(str(part)) for part in command)
    if log:
        with open(log, 'w') as stream:
            result = subprocess.run([str(part) for part in command], env=env, cwd=cwd, stdout=stream, stderr=subprocess.STDOUT)
        if result.returncode:
            sys.exit(f'failed: {printable}\nsee {log}')
    else:
        subprocess.run([str(part) for part in command], env=env, cwd=cwd, check=True)


def build_environment():
    output = subprocess.run(['bash', '-c', f'source {shlex.quote(str(ROOT / "env.sh"))} --build >/dev/null 2>&1; env -0'],
                            check=True, stdout=subprocess.PIPE).stdout
    env = dict(item.split('=', 1) for item in output.decode().split('\0') if '=' in item)
    for key in ('OPENWAVE_SDK', 'OPENWAVE_SYSROOT', 'OPENWAVE_TARGET_TRIPLE', 'OPENWAVE_CMAKE_TOOLCHAIN'):
        if not env.get(key):
            sys.exit(f'env.sh did not define {key}')
    return env


def fresh(path, source=None):
    if path.exists():
        shutil.rmtree(path)
    if source:
        shutil.copytree(source, path, symlinks=True)
    else:
        path.mkdir(parents=True)
    return path


def private_pkgconfig(env, directory, name, prefix, version, libs, cflags, requires=''):
    relative = os.path.relpath(prefix, env['OPENWAVE_SYSROOT'])
    text = (f'prefix=/{relative}\nlibdir=${{prefix}}/lib64\nincludedir=${{prefix}}/include\n\n'
            f'Name: {name}\nDescription: {name}\nVersion: {version}\n'
            + (f'Requires.private: {requires}\n' if requires else '')
            + f'Libs: -L${{libdir}} {libs}\nCflags: {cflags}\n')
    (directory / f'{name}.pc').write_text(text)


def build_components(env, work, stage):
    sdk, sysroot, triple = env['OPENWAVE_SDK'], env['OPENWAVE_SYSROOT'], env['OPENWAVE_TARGET_TRIPLE']
    cc = f'{sdk}/bin/clang --target={triple} --sysroot={sysroot}'
    build, dev, logs = work / 'build', fresh(work / 'dev'), work / 'logs'
    build.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    pkgconfig = fresh(work / 'pkgconfig')
    prefixed = stage / PREFIX.lstrip('/')

    seccomp = fresh(build / 'libseccomp', ROOT / 'third_party/libseccomp-2.6.1')
    tools = dict(env, CC=cc, AR=f'{sdk}/bin/llvm-ar', RANLIB=f'{sdk}/bin/llvm-ranlib')
    run(['./configure', '--host=x86_64-linux-gnu', '--build=x86_64-pc-linux-gnu', f'--prefix={PREFIX}',
         f'--libdir={PREFIX}/lib64', '--disable-static', '--disable-python'], tools, seccomp, logs / 'libseccomp-configure.log')
    run(['make', '-j4'], tools, seccomp, logs / 'libseccomp-build.log')
    run(['make', 'install', f'DESTDIR={stage}'], tools, seccomp, logs / 'libseccomp-install.log')
    private_pkgconfig(env, pkgconfig, 'libseccomp', prefixed, '2.6.1', '-lseccomp', '-I${includedir}')

    lxc = build / 'lxc'
    if lxc.exists():
        shutil.rmtree(lxc)
    meson_env = dict(env, PKG_CONFIG_PATH=str(pkgconfig))
    run(['meson', 'setup', lxc, ROOT / 'third_party/lxc-6.0.6', '--cross-file', ROOT / 'cross/openwave-x86_64.ini',
         f'--prefix={PREFIX}', '--libdir=lib64', '--sysconfdir=/etc', '--localstatedir=/var', '--buildtype=release',
         '-Dc_link_args=-lunwind', '-Dapparmor=false', '-Dtests=false', '-Dman=false', '-Dexamples=false',
         '-Dapi-docs=false', '-Dinit-script=[]', '-Dinstall-init-files=false', '-Dinstall-state-dirs=false',
         '-Dspecfile=false', '-Dpam-cgroup=false', '-Dcoverity-build=false', '-Ddbus=true', '-Dseccomp=true',
         '-Dselinux=true', '-Dcapabilities=true', '-Dopenssl=true'], meson_env, log=logs / 'lxc-configure.log')
    run(['ninja', '-C', lxc, '-j4'], meson_env, log=logs / 'lxc-build.log')
    run(['meson', 'install', '-C', lxc, '--no-rebuild', '--destdir', stage], meson_env, log=logs / 'lxc-install.log')

    make_env = dict(env, PKG_CONFIG_SYSROOT_DIR=sysroot, PKG_CONFIG_PATH=str(pkgconfig),
                    PKG_CONFIG_LIBDIR=f'{sysroot}/usr/lib64/pkgconfig:{sysroot}/usr/share/pkgconfig')
    for library, version, cflags in (('libglibutil', '1.0.83', '-I${includedir} -I${includedir}/gutil'),
                                     ('libgbinder', '1.1.54', '-I${includedir} -I${includedir}/gbinder')):
        source = fresh(build / library, ROOT / 'third_party' / library)
        run(['make', '-j4', 'release', 'pkgconfig', f'CC={cc}'], make_env, source, logs / f'{library}-build.log')
        run(['make', 'install-dev', f'DESTDIR={dev}', 'LIBDIR=/usr/lib64'], make_env, source, logs / f'{library}-install.log')
        private_pkgconfig(env, pkgconfig, library, dev / 'usr', version, f'-l{library[3:]}', cflags,
                          'glib-2.0' if library == 'libglibutil' else 'libglibutil glib-2.0 gobject-2.0')
        for file in (dev / 'usr/lib64').glob(f'{library}.so.*'):
            target = prefixed / 'lib64' / file.name
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists() or target.is_symlink():
                target.unlink()
            if file.is_symlink():
                target.symlink_to(os.readlink(file))
            else:
                shutil.copy2(file, target)

    module = fresh(build / 'gbinder-python', ROOT / 'third_party/gbinder-python')
    run(['cython', '-3', 'gbinder.pyx', '-o', 'gbinder.c'], env, module, logs / 'gbinder-python-cython.log')
    extension = 'gbinder.cpython-314-x86_64-linux-gnu.so'
    run([f'{sdk}/bin/clang', f'--target={triple}', f'--sysroot={sysroot}', '-O2', '-fPIC', '-shared',
         f'-I{sysroot}/usr/include/python3.14', f'-I{dev}/usr/include', f'-I{dev}/usr/include/gbinder',
         f'-I{dev}/usr/include/gutil', f'-I{sysroot}/usr/include/glib-2.0', f'-I{sysroot}/usr/lib64/glib-2.0/include',
         'gbinder.c', '-o', extension, f'-L{dev}/usr/lib64', '-lgbinder', '-lglibutil', '-Wl,--as-needed'],
        env, module, logs / 'gbinder-python-build.log')
    site = prefixed / 'lib/python3.14/site-packages'
    site.mkdir(parents=True, exist_ok=True)
    shutil.copy2(module / extension, site / extension)

    dnsmasq = fresh(build / 'dnsmasq', ROOT / 'third_party/dnsmasq-2.93')
    run(['make', '-j4', f'CC={cc}', f'PREFIX={PREFIX}'], env, dnsmasq, logs / 'dnsmasq-build.log')
    (prefixed / 'sbin').mkdir(parents=True, exist_ok=True)
    shutil.copy2(dnsmasq / 'src/dnsmasq', prefixed / 'sbin/dnsmasq')

    waydroid = fresh(build / 'waydroid')
    source = ROOT / 'third_party/waydroid'
    head = subprocess.run(['git', '-C', source, 'rev-parse', 'HEAD'], check=True, stdout=subprocess.PIPE, text=True).stdout.strip()
    dirty = subprocess.run(['git', '-C', source, 'status', '--porcelain'], check=True, stdout=subprocess.PIPE, text=True).stdout
    if head != WAYDROID_COMMIT or dirty.strip():
        sys.exit(f'Refusing to package Waydroid: source is not clean at {WAYDROID_COMMIT}')
    archive = subprocess.run(['git', '-C', source, 'archive', WAYDROID_COMMIT], check=True, stdout=subprocess.PIPE).stdout
    subprocess.run(['tar', '-x', '-C', waydroid], input=archive, check=True)
    run(['make', '-C', waydroid, 'install', f'DESTDIR={stage}', f'PREFIX={PREFIX}', f'SYSCONFDIR={PREFIX}/etc',
         'USE_SYSTEMD=0', 'USE_DBUS_ACTIVATION=0', 'USE_NFTABLES=0'], env, log=logs / 'waydroid-install.log')
    helpers = ROOT / 'userspace/waydroid'
    run([sys.executable, helpers / 'prepare_apparmor_free.py', '--package', stage, '--prefix', PREFIX], env)
    integrity = subprocess.run([sys.executable, helpers / 'verify_upstream_package.py', '--source', source,
                                '--package', stage, '--no-dbus-activation', '--prefix', PREFIX,
                                '--sysconfdir', PREFIX + '/etc'], check=True, stdout=subprocess.PIPE, text=True).stdout
    (work / 'upstream-integrity.json').write_text(integrity)

    programs = build / 'openwave'
    if programs.exists():
        shutil.rmtree(programs)
    run(['cmake', '-S', helpers, '-B', programs, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
         f'-DCMAKE_TOOLCHAIN_FILE={env["OPENWAVE_CMAKE_TOOLCHAIN"]}', f'-DCMAKE_INSTALL_PREFIX={PREFIX}'],
        env, log=logs / 'openwave-configure.log')
    run(['cmake', '--build', programs, '--parallel', '4'], env, log=logs / 'openwave-build.log')
    run(['cmake', '--install', programs], dict(env, DESTDIR=str(stage)), log=logs / 'openwave-install.log')


def erofs_tool(work):
    tool = ROOT / 'out/android-openwave/deb/root/usr/bin/dump.erofs'
    if not tool.is_file():
        sys.exit(f'{tool} is missing; unpack erofs-utils there first')
    env = dict(os.environ, LD_LIBRARY_PATH=str(tool.parents[1] / 'lib/x86_64-linux-gnu'))
    return lambda image, path: subprocess.run([str(tool), '--cat', f'--path={path}', str(image)], env=env,
                                              check=True, stdout=subprocess.PIPE).stdout


def add_payload(images, stage, version):
    prefixed = stage / PREFIX.lstrip('/')
    target = prefixed / 'images'
    target.mkdir(parents=True, exist_ok=True)
    for name in ('system.img', 'vendor.img'):
        source = images / name
        if not source.is_file() or source.stat().st_size == 0:
            sys.exit(f'missing Android image: {source}')
        shutil.copyfile(source, target / name)
        os.chmod(target / name, 0o644)
    cat = erofs_tool(stage)
    properties = {}
    for line in cat(target / 'system.img', '/system/build.prop').decode(errors='replace').splitlines():
        if '=' in line and not line.startswith('#'):
            key, value = line.split('=', 1)
            properties[key.strip()] = value.strip()
    info = {'package': NAME, 'packageVersion': version,
            'androidVersion': properties.get('ro.build.version.release', ''),
            'apiLevel': int(properties.get('ro.build.version.sdk', '0') or 0),
            'securityPatch': properties.get('ro.build.version.security_patch', ''),
            'build': properties.get('ro.build.display.id', ''),
            'lineageVersion': properties.get('ro.lineage.version', '')}
    if not info['androidVersion'] or not info['apiLevel']:
        sys.exit('system.img has no usable build.prop')
    share = prefixed / 'share/openwave-android'
    share.mkdir(parents=True, exist_ok=True)
    (share / 'android-info.json').write_text(json.dumps(info, indent=2) + '\n')
    licenses = share / 'licenses'
    if licenses.exists():
        shutil.rmtree(licenses)
    licenses.mkdir()
    index = []
    for number, (title, license, relative) in enumerate(LICENSES):
        name = f'component-{number}.txt'
        shutil.copyfile(ROOT / relative, licenses / name)
        index.append({'title': title, 'license': license, 'file': name})
    notice = gzip.decompress(cat(target / 'system.img', '/system/etc/NOTICE.xml.gz')).decode('utf-8', 'replace')
    texts = dict(re.findall(r'<file-content contentId="([^"]+)"><!\[CDATA\[(.*?)\]\]></file-content>', notice, re.S))
    counts = {}
    for identifier, _ in re.findall(r'<file-name contentId="([^"]+)"[^>]*>([^<]*)</file-name>', notice):
        counts[identifier] = counts.get(identifier, 0) + 1
    android = []
    for identifier, text in texts.items():
        text = html.unescape(text).strip()
        heading = next((line.strip() for line in text.splitlines() if line.strip()), 'License')[:80]
        android.append({'title': heading, 'files': counts.get(identifier, 0), 'text': text})
    android.sort(key=lambda entry: (-entry['files'], entry['title']))
    (licenses / 'android.json').write_text(json.dumps(android, ensure_ascii=False))
    index.append({'title': f'Android {info["androidVersion"]} ({len(android)} licenses)', 'license': 'Android', 'file': 'android.json'})
    (licenses / 'index.json').write_text(json.dumps(index, indent=2) + '\n')
    return info


def finish_stage(env, stage):
    prefixed = stage / PREFIX.lstrip('/')
    for entry in stage.iterdir():
        if entry.name != PREFIX.strip('/').split('/')[0]:
            shutil.rmtree(entry) if entry.is_dir() and not entry.is_symlink() else entry.unlink()
    for relative in ('include', 'lib64/pkgconfig', 'share/man', 'share/doc', 'share/applications', 'share/desktop-directories',
                     'share/icons', 'share/metainfo', 'share/bash-completion', 'share/polkit-1'):
        path = prefixed / relative
        if path.exists():
            shutil.rmtree(path)
    for path in list(prefixed.rglob('*')):
        if path.is_file() and not path.is_symlink() and path.suffix in ('.la', '.a'):
            path.unlink()
    if sys.version_info[:2] != (3, 14):
        raise SystemExit('Precompiling the package needs Python 3.14 to match the target')
    for relative in ('lib/waydroid', 'lib/python3.14/site-packages'):
        path = prefixed / relative
        if path.exists():
            subprocess.run([sys.executable, '-m', 'compileall', '-q', '-j', '0', '--invalidation-mode', 'unchecked-hash',
                            '-s', str(stage), '-p', '/', str(path)], check=True)
    strip, readelf = f'{env["OPENWAVE_SDK"]}/bin/llvm-strip', f'{env["OPENWAVE_SDK"]}/bin/llvm-readelf'
    for path in sorted(prefixed.rglob('*')):
        if path.is_symlink() or not path.is_file():
            continue
        with open(path, 'rb') as stream:
            if stream.read(4) != b'\x7fELF':
                continue
        if path.name != 'init.lxc.static':
            subprocess.run([strip, '--strip-unneeded', str(path)], check=True)
        dynamic = subprocess.run([readelf, '-d', str(path)], check=True, stdout=subprocess.PIPE, text=True).stdout
        if any(f'[{name}' in dynamic for name in PRIVATE_LIBRARIES):
            subprocess.run(['patchelf', '--set-rpath', f'{PREFIX}/lib64', str(path)], check=True)
    problems = []
    for path in prefixed.rglob('*'):
        mode = path.lstat().st_mode
        if mode & (stat.S_ISUID | stat.S_ISGID):
            problems.append(f'setuid/setgid: {path}')
        if not path.is_symlink() and mode & stat.S_IWOTH:
            problems.append(f'world-writable: {path}')
        if path.is_symlink():
            resolved = (path.parent / os.readlink(path)).resolve()
            if not str(resolved).startswith(str(prefixed.resolve())):
                problems.append(f'symlink leaves the package: {path} -> {os.readlink(path)}')
    if problems:
        sys.exit('\n'.join(problems))


def host_rpm():
    host = ROOT / 'out/appdeploy-test/host-rpm'
    if not (host / 'usr/bin/rpmbuild').exists():
        subprocess.run(['bash', ROOT / 'userspace/appdeploy/tests/packaging/fetch-host-rpm-tools.sh',
                        str(ROOT / 'out/appdeploy-test')], check=True)
    env = dict(os.environ)
    lib = host / 'usr/lib/x86_64-linux-gnu'
    env.update(LD_LIBRARY_PATH=f'{lib}:' + env.get('LD_LIBRARY_PATH', ''), PATH=f'{host}/usr/bin:' + env['PATH'],
               RPM_CONFIGDIR=str(host / 'usr/lib/rpm'))
    return env


def package(work, stage, version, release, info, key, gnupghome, output):
    prefixed = stage / PREFIX.lstrip('/')
    directories, files = [], []
    for path in sorted(prefixed.rglob('*')):
        relative = '/' + path.relative_to(stage).as_posix()
        if path.is_symlink():
            files.append(f'%attr(-,root,root) "{relative}"')
        elif path.is_dir():
            directories.append(f'%attr(0755,root,root) %dir "{relative}"')
        else:
            mode = 0o755 if path.stat().st_mode & stat.S_IXUSR else 0o644
            os.chmod(path, mode)
            files.append(f'%attr({mode:04o},root,root) "{relative}"')
    owned = [f'%attr(0755,root,root) %dir "{PREFIX}"']
    top = fresh(work / 'rpmbuild')
    for name in ('SPECS', 'RPMS', 'BUILD', 'BUILDROOT', 'SOURCES', 'SRPMS'):
        (top / name).mkdir()
    spec = textwrap.dedent(f'''\
        %global debug_package %{{nil}}
        %global __os_install_post %{{nil}}
        %global _build_id_links none
        AutoReqProv: no
        Name: {NAME}
        Version: {version}
        Release: {release}
        Summary: Android support for OpenWave (Waydroid, Android {info["androidVersion"]})
        License: LGPL-3.0-only AND GPL-3.0-or-later AND GPL-2.0-only AND LGPL-2.1-or-later AND BSD-3-Clause AND Apache-2.0
        BuildArch: x86_64
        Provides: openwave-system-package({NAME}) = {version}
        %description
        Waydroid, LXC and the Android {info["androidVersion"]} system and vendor images for OpenWave.
        Installs below {PREFIX}.
        %install
        cp -a {stage}/. %{{buildroot}}/
        %files
        ''') + '\n'.join(owned + directories + files) + '\n'
    spec_path = top / 'SPECS' / f'{NAME}.spec'
    spec_path.write_text(spec)
    env = host_rpm()
    run(['rpmbuild', '-bb', '--define', f'_topdir {top}', '--define', '_rpmformat 4',
         '--define', '_binary_payload w9T4.zstdio', '--define', '_buildhost openwave',
         '--define', 'use_source_date_epoch_as_buildtime 1', '--define', '_source_date_epoch 1700000000',
         '--define', '_binary_filedigest_algorithm 8', spec_path], env, log=work / 'logs/rpmbuild.log')
    built = next((top / 'RPMS').rglob('*.rpm'))
    output.mkdir(parents=True, exist_ok=True)
    destination = output / built.name
    shutil.copyfile(built, destination)
    run(['rpmsign', '--addsign', '--define', f'_gpg_name {key}', '--define', f'_gpg_path {gnupghome}', destination],
        dict(env, GNUPGHOME=str(gnupghome)), log=work / 'logs/rpmsign.log')
    return destination


def system_key_fingerprint():
    key = ROOT / 'userspace/appdeploy/keys/system/openwave-system.asc'
    listing = subprocess.run(['gpg', '--batch', '--with-colons', '--show-keys', str(key)], check=True,
                             stdout=subprocess.PIPE, text=True).stdout
    return next(line.split(':')[9] for line in listing.splitlines() if line.startswith('fpr:'))


def main():
    parser = argparse.ArgumentParser(description='Build the signed org.openwave.androidsupport system package')
    parser.add_argument('--images', type=Path, required=True, help='directory holding system.img and vendor.img')
    parser.add_argument('--work', type=Path, default=ROOT / 'out/android-package')
    parser.add_argument('--output', type=Path, default=ROOT / 'out/android-package/rpm')
    parser.add_argument('--version', default='1.0.0')
    parser.add_argument('--release', default='1')
    parser.add_argument('--gnupghome', type=Path, default=Path.home() / '.openwave/system-gnupg')
    parser.add_argument('--skip-components', action='store_true', help='reuse the previous component build')
    args = parser.parse_args()
    env = build_environment()
    work = args.work.resolve()
    stage = work / 'stage'
    if not args.skip_components:
        fresh(stage)
        build_components(env, work, stage)
    info = add_payload(args.images.resolve(), stage, args.version)
    finish_stage(env, stage)
    rpm = package(work, stage, args.version, args.release, info, system_key_fingerprint(), args.gnupghome.resolve(),
                  args.output.resolve())
    print(json.dumps({**info, 'file': str(rpm), 'bytes': rpm.stat().st_size}, indent=2))


if __name__ == '__main__':
    main()
