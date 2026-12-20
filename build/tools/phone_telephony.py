#!/usr/bin/env python3
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

BUNDLE = 'System/Applications/com.openwave.phone'
LIBRARIES = ('libglibutil', 'libgbinder', 'libgbinder-radio', 'libmce-glib')
SOURCES = LIBRARIES + ('mce-dev', 'ofono', 'ofono-binder-plugin')
CONFIGURE = ('--disable-static', '--disable-udev', '--disable-bluetooth', '--disable-tools', '--disable-test',
             '--disable-dundee', '--disable-rilmodem', '--disable-isimodem', '--disable-qmimodem',
             '--disable-phonesim', '--disable-cdmamodem', '--disable-atmodem', '--disable-provision',
             '--disable-upower', '--disable-mbimmodem', '--disable-ell', '--disable-sailfish-bt',
             '--disable-sailfish-pushforwarder', '--disable-sailfish-access', '--disable-sailfish-debuglog',
             '--disable-sailfish-provision')


def parse():
    parser = argparse.ArgumentParser()
    for name in ('source-root', 'sysroot', 'sdk', 'triple', 'service', 'identity', 'work', 'output', 'stamp', 'depfile'):
        parser.add_argument(f'--{name}', required=True)
    parser.add_argument('--path', action='append', default=[])
    parser.add_argument('--jobs', default='4')
    return parser.parse_args()


def source_files(directory):
    for current, dirs, names in os.walk(directory):
        dirs[:] = sorted(name for name in dirs if name != '.git')
        for name in sorted(names):
            path = Path(current) / name
            if name != '.git' and path.is_file():
                yield path


class Build:
    def __init__(self, arguments):
        self.arguments = arguments
        self.work = Path(arguments.work).resolve()
        self.stage = self.work / 'stage'
        self.pc = self.work / 'pc'
        self.sources = Path(arguments.source_root).resolve()
        self.sysroot = Path(arguments.sysroot).resolve()
        self.sdk = Path(arguments.sdk).resolve()
        self.bundle = '/' + BUNDLE
        self.environment = dict(os.environ)
        for name in ('PKG_CONFIG_SYSROOT_DIR', 'PKG_CONFIG_PATH'):
            self.environment.pop(name, None)
        paths = [str(self.sdk / 'bin'), self.environment.get('PATH', '')]
        self.environment['PATH'] = os.pathsep.join(paths + [str(Path(p).resolve()) for p in arguments.path])
        self.environment['PKG_CONFIG_LIBDIR'] = str(self.pc)
        self.compiler = ' '.join((str(self.sdk / 'bin/clang'), f'--target={arguments.triple}',
                                  f'--sysroot={self.sysroot}', '-Wno-unused-command-line-argument',
                                  f'-Wl,-rpath-link={self.stage}/usr/lib64', f'-Wl,-rpath,{self.bundle}/lib64'))

    def run(self, log, command, directory):
        with open(self.work / f'{log}.log', 'a') as stream:
            stream.write('$ ' + ' '.join(command) + '\n')
            stream.flush()
            code = subprocess.run(command, cwd=directory, env=self.environment,
                                  stdout=stream, stderr=subprocess.STDOUT).returncode
        if code:
            tail = (self.work / f'{log}.log').read_text(errors='replace').splitlines()[-30:]
            raise SystemExit(f'{log} failed:\n' + '\n'.join(tail))

    def relocate(self, directory, root):
        for path in sorted(directory.glob('*.pc')):
            (self.pc / path.name).write_text(path.read_text().replace('=/usr', f'={root}/usr'))

    def staged(self):
        self.relocate(self.stage / 'usr/lib64/pkgconfig', self.stage)
        for path in sorted((self.stage / BUNDLE / 'lib64/pkgconfig').glob('*.pc')):
            text = path.read_text().replace('=/usr', f'={self.stage}/usr')
            (self.pc / path.name).write_text(text.replace(f'={self.bundle}', f'={self.stage}{self.bundle}'))

    def make(self, log, directory, *extra, targets=('release',), install='install-dev'):
        common = [f'CC={self.compiler}', f'LD={self.compiler}', 'STRIP=llvm-strip', 'LIBDIR=/usr/lib64', *extra]
        self.run(log, ['make', f'-j{self.arguments.jobs}', *targets, *common], directory)
        self.run(log, ['make', install, f'DESTDIR={self.stage}', *common], directory)

    def build(self):
        shutil.rmtree(self.work, ignore_errors=True)
        source = self.work / 'src'
        for directory in (self.stage, self.pc, source):
            directory.mkdir(parents=True)
        for directory in (self.sysroot / 'usr/lib64/pkgconfig', self.sysroot / 'usr/share/pkgconfig'):
            self.relocate(directory, self.sysroot)
        for name in LIBRARIES + ('ofono-binder-plugin',):
            shutil.copytree(self.sources / name, source / name, symlinks=True, ignore=shutil.ignore_patterns('.git'))
        shutil.copytree(self.sources / 'ofono/ofono', source / 'ofono', symlinks=True)
        for patch in sorted(Path(self.arguments.service).resolve().glob('binder-*.patch')):
            self.run('ofono-binder-plugin', ['patch', '-p1', '--no-backup-if-mismatch', '-i', str(patch)],
                     source / 'ofono-binder-plugin')
        for patch in sorted(Path(self.arguments.service).resolve().glob('ofono-*.patch')):
            self.run('ofono', ['patch', '-p1', '--no-backup-if-mismatch', '-i', str(patch)], source / 'ofono')
        for name in LIBRARIES:
            extra = []
            if name == 'libmce-glib':
                extra = [f'CC={self.compiler} -I{self.sources}/mce-dev/include']
            self.make(name, source / name, *extra, targets=('release', 'pkgconfig'))
            self.staged()
        ofono = source / 'ofono'
        machine = subprocess.check_output(['cc', '-dumpmachine'], text=True).strip()
        self.run('ofono', ['./bootstrap'], ofono)
        self.run('ofono', ['./configure', '--host=x86_64-openwave-linux-gnu', f'--build={machine}', '--prefix=/usr',
                           f'--libdir={self.bundle}/lib64', f'--sbindir={self.bundle}/sbin', '--sysconfdir=/etc',
                           '--localstatedir=/var', '--with-systemdunitdir=/usr/lib/systemd/system',
                           '--with-dbusconfdir=/usr/share', f'CC={self.compiler}', 'DBUS_GLIB_CFLAGS= ',
                           'DBUS_GLIB_LIBS= ', *CONFIGURE], ofono)
        self.run('ofono', ['make', f'-j{self.arguments.jobs}', 'noinst_PROGRAMS='], ofono)
        self.run('ofono', ['make', 'install', f'DESTDIR={self.stage}', 'noinst_PROGRAMS='], ofono)
        self.staged()
        self.plugins(ofono)
        plugin = source / 'ofono-binder-plugin'
        self.make('binder-plugin-library', plugin / 'lib', targets=('release', 'pkgconfig'))
        self.staged()
        self.make('binder-plugin', plugin, f'PLUGINDIR={BUNDLE}/lib64/ofono/plugins', install='install')

    def plugins(self, ofono):
        service = Path(self.arguments.service).resolve()
        identity = Path(self.arguments.identity).resolve()
        caller = service / 'openwave-caller.c'
        plugins = (('openwave-history', ('glib-2.0', 'dbus-1'), (caller,)),
                   ('openwave-access', ('glib-2.0', 'dbus-1', 'gio-2.0', 'libselinux'),
                    (caller, identity / 'OpenWaveIdentity.c')))
        for name, packages, extra in plugins:
            flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', *packages],
                                            env=self.environment, text=True).split()
            self.run(name, [*self.compiler.split(), '-shared', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-parameter', '-DVERSION="1.0"', f'-I{ofono}', f'-I{ofono}/include',
                            f'-I{identity}', '-o', str(self.work / f'{name}.so'),
                            str(service / f'{name}.c'), *map(str, extra), *flags], ofono)

    def soname(self, path):
        text = subprocess.check_output([str(self.sdk / 'bin/llvm-readelf'), '-d', str(path)], text=True)
        found = re.search(r'\(SONAME\).*?\[(.*?)\]', text)
        return found[1] if found else path.name

    def place(self, source, destination, mode=0o644, strip=False):
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)
        destination.chmod(mode)
        if strip:
            self.run('strip', [str(self.sdk / 'bin/llvm-strip'), '--strip-unneeded', str(destination)], self.work)

    def assemble(self):
        output = Path(self.arguments.output).resolve()
        shutil.rmtree(output, ignore_errors=True)
        bundle = output / BUNDLE
        libraries = [path for path in sorted((self.stage / 'usr/lib64').glob('lib*.so*'))
                     if path.is_file() and not path.is_symlink()]
        for path in libraries:
            self.place(path, bundle / 'lib64' / self.soname(path), strip=True)
        self.place(self.stage / BUNDLE / 'sbin/ofonod', bundle / 'sbin/ofonod', 0o755, strip=True)
        self.place(self.stage / BUNDLE / 'lib64/ofono/plugins/binderplugin.so',
                   bundle / 'lib64/ofono/plugins/binderplugin.so', strip=True)
        for name in ('openwave-history.so', 'openwave-access.so'):
            self.place(self.work / name, bundle / 'lib64/ofono/plugins' / name, strip=True)
        for name in SOURCES:
            directory = self.sources / ('ofono/ofono' if name == 'ofono' else name)
            for notice in sorted(directory.iterdir()):
                if notice.is_file() and notice.name in ('COPYING', 'LICENSE'):
                    self.place(notice, bundle / 'share/data/licenses' / name / notice.name)
        service = Path(self.arguments.service).resolve()
        self.place(service / 'ofono.service', output / 'usr/lib/systemd/system/ofono.service')
        self.place(service / 'ofono.conf', output / 'usr/share/dbus-1/system.d/ofono.conf')
        wants = output / 'usr/lib/systemd/system/multi-user.target.wants'
        wants.mkdir(parents=True)
        (wants / 'ofono.service').symlink_to('../ofono.service')
        for directory in [output, *(p for p in output.rglob('*') if p.is_dir() and not p.is_symlink())]:
            directory.chmod(0o755)


def main():
    arguments = parse()
    missing = [name for name in SOURCES if not (Path(arguments.source_root) / name).is_dir()]
    if missing:
        raise SystemExit('missing sources in third_party: ' + ', '.join(missing))
    build = Build(arguments)
    build.build()
    build.assemble()
    inputs = []
    for name in SOURCES:
        inputs += source_files(Path(arguments.source_root) / name)
    inputs += source_files(Path(arguments.service))
    inputs += source_files(Path(arguments.identity))
    Path(arguments.depfile).parent.mkdir(parents=True, exist_ok=True)
    Path(arguments.depfile).write_text(
        arguments.stamp + ': ' + ' '.join(str(path.resolve()).replace(' ', '\\ ') for path in inputs) + '\n')
    Path(arguments.stamp).parent.mkdir(parents=True, exist_ok=True)
    Path(arguments.stamp).write_text('built\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
