#!/usr/bin/env python3
"""Assemble a runtime-only tree, checking every ELF dependency before publishing.

The SDK remains the source of development libraries. Existing rootfs state is
preserved; --base allows the one-time migration of the legacy installation.
"""

import argparse
import json
import os
import posixpath
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import openwave_bundle_deploy as bundle_deploy
from openwave_policy import policy_name, policy_relative
sys.path.insert(0, str(ROOT / 'scripts'))
from openwave_runtime_loader import guest_path, library_aliases, verify_core_loader
from openwave_graphics_runtime import MESA_RECORD, verify_mesa_runtime
TRIPLE = os.environ.get('OPENWAVE_TARGET_TRIPLE', 'x86_64-unknown-openwave')
SDK = Path(os.environ.get('OPENWAVE_SDK', ROOT / 'toolchain'))
SYSROOT = Path(os.environ.get('OPENWAVE_SYSROOT', SDK / 'sysroot' / TRIPLE)).resolve()
RPATH_FIXES = []
STAGE = Path(os.environ.get('OPENWAVE_RUNTIME_STAGE', ROOT / 'out/staging' / TRIPLE / 'userspace')).resolve()
RUNTIME = Path(os.environ.get('OPENWAVE_ROOTFS', ROOT / 'rootfs')).resolve()
BIN = { 'busybox', 'sh', 'env', 'ip', 'mount', 'umount', 'dbus-daemon', 'udevadm', 'pipewire', 'wireplumber',
       'wpctl', 'nm-online', 'getent', 'iconv', 'locale', 'gsettings', 'gio', 'gdbus',
       'bwrap', 'python3', 'python3.14', 'phoc'}
SBIN = {'NetworkManager', 'avahi-daemon', 'iconvconfig',
        'iptables-apply',
        'xtables-legacy-multi', 'iptables', 'iptables-legacy',
        'iptables-restore', 'iptables-legacy-restore', 'iptables-save',
        'iptables-legacy-save', 'ip6tables', 'ip6tables-legacy',
        'ip6tables-restore', 'ip6tables-legacy-restore', 'ip6tables-save',
        'ip6tables-legacy-save'}
SHARE = {'X11', 'alsa', 'alsa-card-profile', 'applications', 'avahi', 'dbus-1',
         'desktop-directories', 'icons', 'metainfo',
         'drirc.d', 'fontconfig', 'fonts', 'glib-2.0',
         'libdrm', 'licenses', 'locale', 'ocean-browser', 'openwave-android',
         'pipewire', 'pixmaps', 'spa-0.2', 'wireplumber',
         'xkeyboard-config-2', 'xml', 'zoneinfo', 'xdg-desktop-portal'}
QML = {'OpenWave/Application', 'OpenWave/Cover', 'OpenWave/Overlay', 'OpenWave/Fonts', 'OpenWave/Theme', 'OpenWave/Controls', 'QML', 'QtQml', 'QtQml/Models', 'QtQml/WorkerScript', 'QtQuick',
       'QtQuick/Window', 'QtQuick/Controls', 'QtQuick/Controls/impl',
       'QtQuick/Controls/Basic', 'QtQuick/Controls/Basic/impl',
       'QtQuick/Controls/Fusion', 'QtQuick/Controls/Fusion/impl',
       'QtQuick/Templates', 'QtQuick/Effects', 'QtQuick/Layouts',
       'QtQuick/Shapes', 'QtQuick/Dialogs', 'QtQuick/Dialogs/quickimpl',
       'Qt/labs/folderlistmodel', 'QtWayland/Compositor', 'QtWayland/Compositor/XdgShell'}
PLUGINS = {'platforms/libqeglfs.so', 'platforms/libqwayland.so', 'platforms/libhwcomposer.so',
           'egldeviceintegrations/libqeglfs-kms-integration.so',
           'wayland-shell-integration/libxdg-shell.so',
           'wayland-graphics-integration-client/libqt-plugin-wayland-egl.so',
           'wayland-graphics-integration-server/libqt-wayland-compositor-wayland-egl.so',
           'wayland-graphics-integration-server/libqt-wayland-compositor-linux-dmabuf-unstable-v1.so',
           'platforminputcontexts/libcomposeplatforminputcontextplugin.so',
           'sqldrivers/libqsqlite.so', 'iconengines/libqsvgicon.so',
           'tls/libqopensslbackend.so'}
HYBRIS = Path('usr/lib64/hybris')
HYBRIS_PLUGIN = Path('usr/plugins/platforms/libhwcomposer.so')
PHOC = Path('usr/bin/phoc')
PHOC_LIBRARIES = Path('usr/lib64/phoc')
CONTAINER_SETTINGS = Path('usr/lib/systemd/system/openwave-ocean.service.d/30-android-container.conf')
DEVEL = {'include', 'cmake', 'pkgconfig', 'objects-Release', 'metatypes',
         'mkspecs', 'modules', 'sbom', 'glib-2.0', 'icu', 'libpng', 'audit',
         'gobject-introspection'}
ENGINE_LIBRARY_DIRECTORIES = {'gstreamer-1.0', 'wpe-webkit-2.0', 'gio'}
ENGINE_BUNDLE = 'com.openwave.ocean'
DEVEL_EXT = {'.a', '.o', '.la', '.prl', '.pc', '.cmake', '.h', '.hpp', '.qmltypes'}

LEGACY_APPS = {'ocean-launcher', 'ocean-browser', 'ocean-files', 'ocean-settings', 'openwave-shell'}
SERVICES = {'openwave-portal', 'wallpaperagentd', 'timed', 'connectivityd', 'audiod', 'xdg-desktop-portal-openwave'}
BUNDLES = {'com.openwave.shell': 'ocean-launcher', 'com.openwave.ocean': 'ocean',
           'com.openwave.files': 'ocean-files', 'com.openwave.settings': 'ocean-settings',
           'com.openwave.photos': 'ocean-photos', 'com.openwave.unarchiver': 'ocean-unarchiver',
           'com.openwave.calculator': 'ocean-calculator', 'com.openwave.phone': 'ocean-phone'}

ANDROID_PACKAGE_TREES = ('usr/lib/waydroid', 'usr/libexec/lxc', 'usr/lib64/lxc', 'usr/share/lxc',
                         'usr/share/waydroid-extra', 'usr/libexec/openwave-waydroid', 'usr/share/openwave-waydroid')
ANDROID_PACKAGE_FILES = {
    'usr/bin/waydroid', 'usr/sbin/init.lxc', 'usr/sbin/init.lxc.static', 'usr/sbin/dnsmasq',
    'usr/libexec/openwave-waydroid-binder.py', 'usr/libexec/openwave-waydroid-windows.py',
    'usr/libexec/openwave-waydroid-first-run.py', 'usr/libexec/openwave-waydroid-share.py',
    'usr/libexec/openwave-waydroid-home.py', 'System/Services/waydroidd', 'System/Services/waydroidd-launcher',
    'System/Services/waydroid-privd', 'System/Tests/waydroid-manager-qa', 'etc/local.d/zy-openwave-android.start',
    'usr/share/applications/Waydroid.desktop', 'usr/share/applications/waydroid.app.install.desktop',
    'usr/share/applications/waydroid.market.desktop', 'usr/share/desktop-directories/waydroid.directory',
    'usr/share/metainfo/id.waydro.waydroid.metainfo.xml', 'usr/share/icons/hicolor/512x512/apps/waydroid.png',
    'etc/xdg/menus/applications-merged/waydroid.menu', 'usr/share/polkit-1/actions/id.waydro.Container.policy',
    'usr/share/dbus-1/system.d/org.openwave.WaydroidPrivd.conf',
    'usr/share/dbus-1/system-services/org.openwave.WaydroidPrivd.service'}
ANDROID_PACKAGE_LIBRARIES = ('liblxc.so', 'libgbinder.so', 'libglibutil.so', 'libseccomp.so')


def android_package_path(rel):
    text = rel.as_posix()
    p = rel.parts
    if text in ANDROID_PACKAGE_FILES or any(text == tree or text.startswith(tree + '/') for tree in ANDROID_PACKAGE_TREES):
        return True
    if len(p) == 3 and p[:2] in (('usr', 'bin'), ('bin',)) and p[2].startswith('lxc-'):
        return True
    if len(p) == 3 and p[:2] == ('usr', 'lib64') and p[2].startswith(ANDROID_PACKAGE_LIBRARIES):
        return True
    return text.startswith('usr/lib64/python3.14/site-packages/gbinder')


def container_mount_points(tree):
    """Folders where the shell's service mounts Android's. The system image is read-only, so they must be in it."""
    settings = tree / CONTAINER_SETTINGS
    if not settings.is_file():
        return []
    return [line.rpartition(':/')[2] for line in settings.read_text().splitlines()
            if line.startswith(('BindPaths=', 'BindReadOnlyPaths='))]


def runtime_path(rel):
    p = rel.parts
    if android_package_path(rel):
        return False
    if rel.as_posix() == 'usr/share/dbus-1/system-services/id.waydro.Container.service':
        return False
    if rel.as_posix() == 'usr/lib/waydroid/tools/services/openwave_android_provider.py' \
            or (p[:3] == ('usr', 'lib', 'waydroid') and '__pycache__' in p):
        return False
    if len(p) >= 3 and p[:2] == ('usr', 'bin') and p[2] in LEGACY_APPS:
        return False
    if len(p) >= 3 and p[:2] == ('usr', 'libexec') and p[2] in SERVICES:
        return False
    if len(p) >= 3 and p[:3] == ('usr', 'share', 'ocean-browser'):
        return False
    if p[0] in ('System', 'Applications') and (rel.suffix in DEVEL_EXT or '.git' in p):
        return False
    if rel.as_posix() in {'usr/lib/fonts/SourceSansPro-ExtraLight.otf',
                          'usr/lib64/fonts/SourceSansPro-ExtraLight.otf'}:
        return False
    if p[0] != 'usr':
        return True
    if rel.suffix in DEVEL_EXT or '.git' in p or '__MACOSX' in p or rel.name == '.DS_Store':
        return False
    if len(p) < 3:
        return False
    kind, name = p[1:3]
    if kind == 'bin':
        return name in BIN
    if kind == 'sbin':
        return name in SBIN
    if kind == 'libexec':
        return not name.startswith(('qt-', 'qt_', 'nm-initrd-')) and name != 'gstreamer-1.0'
    if kind == 'share':
        return name in SHARE
    if kind == 'plugins':
        plugin = '/'.join(p[2:])
        return plugin in PLUGINS or (name == 'imageformats') or (name == 'generic' and rel.name.startswith('libqevdev'))
    if kind == 'qml':
        if '/'.join(p[2:-1]) in QML:
            return True
        for count in range(len(p)-1, 2, -1):
            directory = '/'.join(p[2:count])
            if (SYSROOT / 'usr/qml' / directory / 'qmldir').exists():
                return directory in QML
        return False
    if kind in ('lib', 'lib64'):
        if name in DEVEL or name in ENGINE_LIBRARY_DIRECTORIES or p[2:5] == ('qt6', 'qml', 'org'):
            return False
        if len(p) == 3:
            return name == 'fonts'  # top-level shared libraries added by ELF closure
        return True
    return False


def source_file_allowed(source_index, rel):
    if rel.parts[:3] == ('usr', 'libexec', 'wpe-webkit-2.0') and source_index != 2:
        return False
    if rel.is_relative_to(PHOC_LIBRARIES) and source_index != 2:  # Only in images with openwave_phoc.
        return False
    return not (source_index > 0 and rel.parts[:2] in (('etc', 'selinux'), ('etc', 'runlevels')))


def busybox_applet(source, relative):
    """Keep installed applet links when /bin is merged into /usr/bin."""
    if relative.parent not in (Path('usr/bin'), Path('usr/sbin')) or not source.is_symlink():
        return False
    target = os.readlink(source)
    guest_target = posixpath.normpath(posixpath.join('/' + relative.parent.as_posix(), target))
    return guest_target in ('/bin/busybox', '/usr/bin/busybox')


def follow_directory_links(resources, links):
    """Move files staged below a linked directory (/bin) to where the link points (/usr/bin).

    The base tree's own files there win. For x86_64 they include every program, so only other
    processors, whose base programs are left out, need the staged ones.
    """
    moved = {}
    for link in links:
        target = os.readlink(resources[link])
        target = Path(posixpath.normpath(posixpath.join('/' + link.parent.as_posix(), target)).lstrip('/'))
        for rel, src in resources.items():
            if link in rel.parents:
                relative = target / rel.relative_to(link)
                if relative not in resources:
                    moved[relative] = src
    return {**resources, **moved}


def copy_file(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.is_dir() and not dst.is_symlink():
        shutil.rmtree(dst)
    elif dst.exists() or dst.is_symlink():
        dst.unlink()
    if src.is_symlink():
        target = os.readlink(src)
        if src.is_dir():
            dst.symlink_to(target)
        elif not target.startswith('/') and (src.parent / target).resolve().is_relative_to(SDK.resolve()):
            resolved = (src.parent / target).resolve()
            if not target.startswith('../') and (src.parent / target).parent == src.parent:
                dst.symlink_to(target)
            else:
                shutil.copy2(resolved, dst)
        else:
            dst.symlink_to(target)
    else:
        shutil.copy2(src, dst)


def files(prefix):
    for directory, dirs, names in os.walk(prefix, followlinks=True):
        rel_directory = Path(directory).relative_to(prefix)
        if rel_directory.parts and rel_directory.parts[0] == 'usr':
            dirs[:] = [d for d in dirs if d not in ('.git', '__MACOSX')]
        for name in names:
            yield Path(directory) / name
        for name in list(dirs):
            path = Path(directory) / name
            if path.is_symlink() and (os.readlink(path).startswith('/') or path.resolve().is_relative_to(prefix.resolve())):
                dirs.remove(name)
                yield path


def elf(path):
    if path.is_symlink() or not path.is_file():
        return False
    with path.open('rb') as stream:
        return stream.read(4) == b'\x7fELF'


def elf_machine(path):
    with path.open('rb') as stream:
        header = stream.read(20)
    return int.from_bytes(header[18:20], 'little') if header[:6] == b'\x7fELF\x02\x01' else None


def expected_machine():
    return 62 if TRIPLE.split('-')[0] == 'x86_64' else 183


def foreign_program(path):
    """A program or library in the base tree that was built for another processor."""
    return elf(path) and elf_machine(path) != expected_machine()


def normalize_python_launcher(tree):
    executable = guest_path(tree, '/usr/bin/python3.14')
    if not elf(executable) or not executable.stat().st_mode & 0o111:
        raise RuntimeError('OpenWave needs the target Python 3.14 executable')
    if not any(guest_path(tree, f'/usr/{lib}/python3.14/encodings/__init__.py').is_file()
               for lib in ('lib', 'lib64')):
        raise RuntimeError('OpenWave needs the Python 3.14 standard library')
    directory = guest_path(tree, '/usr/bin')
    launcher = directory / 'python3'
    if launcher.exists() and not launcher.is_symlink():
        raise RuntimeError('Refusing to replace a separate Python interpreter')
    if launcher.is_symlink():
        launcher.unlink()
    launcher.symlink_to('python3.14')
    environment = directory / 'env'
    if not guest_path(tree, '/usr/bin/env').is_file():
        if not elf(guest_path(tree, '/bin/busybox')):
            raise RuntimeError('OpenWave needs /usr/bin/env or the target BusyBox env applet')
        if environment.is_symlink():
            environment.unlink()
        environment.symlink_to('busybox')


def private_libraries(rel):
    """Directories that this file finds libraries in before the system's."""
    if rel.parts[0] in ('System', 'Applications'):
        bundle = Path(*rel.parts[:3 if rel.parts[0] == 'System' else 2])
        return [bundle / 'lib', bundle / 'lib64']
    if rel.is_relative_to(HYBRIS) or rel == HYBRIS_PLUGIN:
        return [HYBRIS]
    if rel == PHOC or rel.is_relative_to(PHOC_LIBRARIES):
        return [PHOC_LIBRARIES]
    return []


def needed(path):
    if elf_machine(path) != expected_machine():
        raise RuntimeError(f'Wrong ELF architecture in {path}; expected {TRIPLE}')
    info = subprocess.check_output([str(SDK / 'bin/llvm-readelf'), '-d', '-l', str(path)], text=True)
    names = re.findall(r'\(NEEDED\).*?\[(.*?)\]', info)
    interpreter = re.search(r'Requesting program interpreter: (.*?)\]', info)
    if interpreter:
        names.append(Path(interpreter[1]).name)
    for rpath in re.findall(r'\((?:RPATH|RUNPATH)\).*?\[(.*?)\]', info):
        entries = rpath.split(':')
        valid = [entry for entry in entries if entry.startswith('$ORIGIN') or entry.startswith(('/usr/', '/lib', '/System/Applications/', '/Applications/'))]
        if valid != entries:
            patcher = SDK / 'bin/patchelf'
            if not patcher.is_file():
                found = shutil.which('patchelf')
                if not found:
                    raise RuntimeError(f'Install host patchelf to remove development RPATH in {path}: {rpath}')
                patcher = Path(found)
            subprocess.run([str(patcher), '--set-rpath', ':'.join(valid), str(path)], check=True)
            RPATH_FIXES.append({'file': str(path.relative_to(next(parent for parent in path.parents if parent.name.startswith('.rootfs-')))), 'before': rpath, 'after': ':'.join(valid)})
    return names


SELINUX_STAGE_FILES = (
    'etc/selinux/config',
    'etc/selinux/openwave/contexts/files/file_contexts',
    'etc/selinux/openwave/build-manifest.json',
)


def install_selinux_policy(tree, stage):
    source_policy = stage / policy_relative()
    if not source_policy.exists() and not source_policy.is_symlink():
        return False
    entries = [Path(policy_relative())] + [Path(name) for name in SELINUX_STAGE_FILES]
    for relative in entries:
        source = stage / relative
        if source.is_symlink() or not source.is_file():
            raise RuntimeError(f'Staged SELinux artifact is missing or not a regular file: {source}')
    policy_directory = tree / 'etc/selinux/openwave/policy'
    if policy_directory.is_symlink():
        raise RuntimeError(f'Symlink in trusted configuration path: {policy_directory}')
    policy_directory.mkdir(parents=True, exist_ok=True)
    for stale in policy_directory.glob('policy.*'):
        if stale.name != policy_name():
            stale.unlink()
    for relative in entries:
        copy_file(stage / relative, tree / relative)
    return True


def normalize_trusted_metadata(tree):
    """Apply appd's fixed trusted-config path requirements after overlays."""
    root = tree.resolve()
    for relative, expected_type, mode in (
        ('etc', 'directory', 0o755),
        ('etc/openwave', 'directory', 0o755),
        ('etc/dbus-1', 'directory', 0o755),
        ('etc/selinux', 'directory', 0o755),
        ('etc/selinux/openwave', 'directory', 0o755),
        ('etc/selinux/openwave/policy', 'directory', 0o755),
        ('etc/selinux/openwave/contexts', 'directory', 0o755),
        ('etc/selinux/openwave/contexts/files', 'directory', 0o755),
        ('etc/openwave/appd.conf', 'file', 0o644),
        ('etc/selinux/config', 'file', 0o644),
        (policy_relative(), 'file', 0o644),
        ('etc/selinux/openwave/contexts/files/file_contexts', 'file', 0o644),
    ):
        path = root / relative
        try:
            info = path.lstat()
        except FileNotFoundError as error:
            raise RuntimeError(f'Missing trusted configuration path: {path}') from error
        if path.is_symlink():
            raise RuntimeError(f'Symlink in trusted configuration path: {path}')
        if expected_type == 'directory' and not path.is_dir():
            raise RuntimeError(f'Expected directory in trusted configuration path: {path}')
        if expected_type == 'file' and not path.is_file():
            raise RuntimeError(f'Expected regular file in trusted configuration path: {path}')
        path.chmod(mode)
        if path.stat().st_mode & 0o7777 != mode:
            raise RuntimeError(f'Could not normalize trusted configuration path mode: {path}')
    dbus = root / 'etc/dbus-1'
    for path in dbus.glob('*.conf'):
        info = path.lstat()
        if path.is_symlink() or not path.is_file():
            raise RuntimeError(f'Invalid D-Bus configuration object: {path}')
        path.chmod(0o644)


def assemble(base):
    build = Path(tempfile.mkdtemp(prefix='.rootfs-', dir=RUNTIME.parent))
    libraries = {}
    resources = {}
    library_priorities = {}
    foreign = set()
    try:
        for source_index, source in enumerate((base, SYSROOT, STAGE)):
            if not source.exists():
                continue
            for directory, dirs, names in os.walk(source):
                rel_dir = Path(directory).relative_to(source)
                if rel_dir.parts and rel_dir.parts[0] != 'usr':
                    dest_dir = build / rel_dir
                    dest_dir.mkdir(parents=True, exist_ok=True)
                    dest_dir.chmod(Path(directory).stat().st_mode & 0o7777)
            for src in files(source):
                rel = src.relative_to(source)
                if source_index == 0 and TRIPLE.split('-')[0] != 'x86_64' and foreign_program(src):
                    if source_file_allowed(source_index, rel) and runtime_path(rel):
                        foreign.add(rel)
                    continue
                for ancestor in reversed(rel.parents):
                    if ancestor == Path('.'):
                        continue
                    origin = source / ancestor
                    target = build / ancestor
                    if target.is_dir() and origin.is_dir():
                        target.chmod(origin.stat().st_mode & 0o7777)
                if '.so' in src.name:
                    if rel.parent.as_posix() in ('lib', 'lib64', 'usr/lib', 'usr/lib64'):
                        priority = (source_index, {'lib64': 4, 'usr/lib64': 3, 'lib': 2, 'usr/lib': 1}[rel.parent.as_posix()])
                        if priority > library_priorities.get(src.name, (-1, -1)):
                            libraries[src.name] = (src, rel)
                            library_priorities[src.name] = priority
                    elif rel.parts[0] not in ('System', 'Applications'):
                        libraries.setdefault(src.name, (src, rel))
                if source_file_allowed(source_index, rel) and (runtime_path(rel) or busybox_applet(src, rel)):
                    resources[rel] = src
        links = [rel for rel, src in resources.items() if src.is_symlink() and src.is_dir()]
        if TRIPLE.split('-')[0] != 'x86_64':
            resources = follow_directory_links(resources, links)
        missing_programs = sorted(rel.as_posix() for rel in foreign if rel not in resources)
        if missing_programs:
            print(f'Not available for {TRIPLE}, left out of the runtime: {len(missing_programs)} base files')
        resources = {rel: src for rel, src in resources.items() if not any(link in rel.parents for link in links)}
        # An app whose program does not exist for this processor is left out as a whole.
        unavailable_bundles = sorted(appid for appid, exe in BUNDLES.items()
                                     if f'System/Applications/{appid}/bin/{exe}' in missing_programs)
        for appid in unavailable_bundles:
            bundle = Path('System/Applications') / appid
            entry = Path('usr/share/applications') / f'{appid}.desktop'
            resources = {rel: src for rel, src in resources.items() if not rel.is_relative_to(bundle) and rel != entry}
            shutil.rmtree(build / bundle, ignore_errors=True)
            print(f'{appid} is not available for {TRIPLE}')
        for rel, src in resources.items():
            copy_file(src, build / rel)
        engine = build / 'System/Applications' / ENGINE_BUNDLE
        if engine.is_dir():
            patchelf = shutil.which('patchelf') or str(SDK / 'bin/patchelf')
            copied = bundle_deploy.deploy_payload(engine, f'/System/Applications/{ENGINE_BUNDLE}', [SYSROOT, base], patchelf=patchelf)
            print(f'Web engine deployed into {ENGINE_BUNDLE}: {len(copied)} files')
        normalize_python_launcher(build)
        for source_index, source in enumerate((base, SYSROOT, STAGE)):
            if not source.exists():
                continue
            for directory, dirs, names in os.walk(source):
                rel = Path(directory).relative_to(source)
                dest = build / rel
                if dest.is_dir():
                    dest.chmod(Path(directory).stat().st_mode & 0o7777)
        for src in (SYSROOT / 'usr/lib64').glob('libopenwave-*.so*'):
            libraries[src.name] = (src, Path('usr/lib64') / src.name)
        dynamic = ['libnss_files.so.2', 'libnss_dns.so.2', 'libnss_compat.so.2',
                   'libEGL.so.1', 'libGLESv2.so.2', 'libgbm.so.1']
        selinux = ['libselinux.so.1', 'libsepol.so.2']
        if any((SYSROOT / 'usr/lib64' / name).exists() for name in selinux):
            if not all((SYSROOT / 'usr/lib64' / name).is_file() for name in selinux):
                raise RuntimeError('Incomplete SELinux SDK: build libselinux and libsepol with ./build-openwave')
            dynamic.extend(selinux)
        engine_payload = tuple(engine / directory for directory in bundle_deploy.PAYLOAD_DIRECTORIES) if engine.is_dir() else ()
        queue = [p for p in files(build) if elf(p) and not any(directory in p.parents for directory in engine_payload)]
        requested = set(dynamic)
        scanned = set()
        while queue or requested:
            for name in sorted(requested):
                if name not in libraries:
                    if name == 'libsystemd.so.0':
                        continue  # The image step installs it with systemd.
                    raise RuntimeError(f'Missing target runtime dependency: {name}')
                src, rel = libraries[name]
                dest = build / rel
                if dest.exists() or dest.is_symlink():
                    continue
                copy_file(src, dest)
                while dest.is_symlink():
                    target = os.readlink(dest)
                    rel = Path(target.lstrip('/')) if target.startswith('/') else rel.parent / target
                    dest = build / rel
                    if dest.exists():
                        break
                    origin = src.parent / target if not target.startswith('/') else SYSROOT / target.lstrip('/')
                    copy_file(origin, dest)
                    src = origin
                if elf(dest):
                    queue.append(dest)
            requested = set()
            while queue:
                path = queue.pop()
                if path in scanned:
                    continue
                scanned.add(path)
                dependencies = needed(path)
                private_libs = [build / directory for directory in private_libraries(path.relative_to(build))]
                requested.update(name for name in dependencies if not any((directory / name).is_file() for directory in private_libs))
        if engine.is_dir():
            copied = bundle_deploy.private_closure(
                engine, f'/System/Applications/{ENGINE_BUNDLE}', {name: src for name, (src, _rel) in libraries.items()},
                [build / 'usr/lib64', build / 'usr/lib', build / 'lib64', build / 'lib'], needed, patchelf=patchelf)
            payload_elfs = [p for directory in engine_payload for p in directory.rglob('*') if elf(p)]
            scanned.update(payload_elfs)
            print(f'Web engine libraries private to {ENGINE_BUNDLE}: {len(copied)} copied, {len(payload_elfs)} ELF files')
        for name in ('dev', 'proc', 'sys', 'run', 'tmp', 'var', 'Data', 'System', 'System/Applications', 'System/Services', 'Applications',
                     *container_mount_points(build)):
            (build / name).mkdir(exist_ok=True)
        (build / 'tmp').chmod(0o1777)
        build.chmod(0o755)
        install_selinux_policy(build, STAGE)
        normalize_trusted_metadata(build)
        for name in ('usr', 'usr/bin', 'usr/libexec', 'usr/share',
                     'usr/share/applications', 'usr/share/pixmaps',
                     'var', 'var/lib'):
            (build / name).chmod(0o755)
        for root in ('System', 'System/Applications', 'System/Services', 'Applications'):
            (build / root).chmod(0o755)
        for bundle_root in ('System/Applications', 'Applications'):
            for bundle in (build / bundle_root).iterdir():
                if not bundle.is_dir() or bundle.is_symlink():
                    raise RuntimeError(f'Invalid installed bundle directory: {bundle}')
                manifest_path = bundle / 'manifest.json'
                if manifest_path.stat().st_size > 65536:
                    raise RuntimeError(f'Oversized manifest: {manifest_path}')
                manifest = json.loads(manifest_path.read_text())
                appid = bundle.name
                executable = manifest.get('executable', '')
                if manifest.get('id') != appid or manifest.get('schemaVersion') != 1 or not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]*(?:\.[A-Za-z0-9][A-Za-z0-9_-]*){2,}', appid):
                    raise RuntimeError(f'Installed app has a wrong ID or manifest version: {appid}')
                if not executable.startswith('bin/') or any(part in ('', '.', '..') for part in executable.split('/')) or not (bundle / executable).is_file():
                    raise RuntimeError(f'Invalid bundle executable: {appid}')
                if appid in BUNDLES and executable != f'bin/{BUNDLES[appid]}':
                    raise RuntimeError(f'System app has the wrong executable name: {appid}')
                declaration = bundle / 'Application.toml'
                if not declaration.is_file():
                    raise RuntimeError(f'Bundle has no Application.toml: {appid}')
                generated = subprocess.run(
                    [sys.executable, str(ROOT / 'cmake/openwave-bundle-manifest.py'), str(declaration), '/dev/stdout']
                    + (['--system'] if bundle_root == 'System/Applications' else []),
                    capture_output=True, text=True)
                if generated.returncode != 0 or json.loads(generated.stdout) != manifest:
                    raise RuntimeError(f'manifest.json of {appid} does not match its Application.toml '
                                       f'(generator exit {generated.returncode}): {generated.stderr}\n--- generated\n{generated.stdout}\n--- installed\n{json.dumps(manifest, indent=2)}')
                import importlib.util
                generator_spec = importlib.util.spec_from_file_location('bundle_manifest', ROOT / 'cmake/openwave-bundle-manifest.py')
                generator_module = importlib.util.module_from_spec(generator_spec)
                generator_spec.loader.exec_module(generator_module)
                expected_desktop = generator_module.desktop_entry(generated.stdout)
                installed_desktop = bundle / 'share/applications' / f'{appid}.desktop'
                if expected_desktop is not None and (not installed_desktop.is_file() or installed_desktop.read_text() != expected_desktop):
                    raise RuntimeError(f'The desktop entry of {appid} is missing or does not match its Application.toml')
                if bundle_root == 'System/Applications' and installed_desktop.is_file():
                    entry_link = build / 'usr/share/applications' / f'{appid}.desktop'
                    if entry_link.is_symlink() or entry_link.exists():
                        entry_link.unlink()
                    entry_link.symlink_to(os.path.relpath(installed_desktop, entry_link.parent))
                for directory in ('bin', 'sbin', 'lib', 'lib64', 'plugins', 'qml', 'resources', 'resources/images',
                                  'resources/sounds', 'resources/fonts', 'share', 'share/icons', 'share/translations',
                                  'share/data'):
                    (bundle / directory).mkdir(exist_ok=True)
                for directory, dirs, names in os.walk(bundle):
                    Path(directory).chmod(0o755)
                    for name in dirs + names:
                        path = Path(directory) / name
                        if path.is_symlink():
                            raise RuntimeError(f'Symlinks are not accepted in installed bundles: {path}')
                        if path.is_file():
                            path.chmod(0o755 if os.access(path, os.X_OK) else 0o644)
        # The image step installs these later, from systemd, D-Bus and the appd package.
        installed_later = {'init', 'usr/bin/dbus-daemon', 'System/Services/openwave-launch'} & set(missing_programs)
        required = ['init'] + [f'System/Applications/{appid}/bin/{exe}' for appid, exe in BUNDLES.items()
                               if appid not in unavailable_bundles]
        required += [f'System/Services/{name}' for name in SERVICES | {'openwave-launch'}]
        required = [rel for rel in required if rel not in installed_later]
        for rel in required:
            if not (build / rel).exists():
                raise RuntimeError(f'Missing runtime entry point: {rel}')
        for path in files(build):
            if path.relative_to(build).parts[0] == 'usr' and path.suffix in DEVEL_EXT:
                raise RuntimeError(f'Development file in rootfs: {path}')
            if path.is_symlink() and ('toolchain' in os.readlink(path) or 'fakeroot' in os.readlink(path)):
                raise RuntimeError(f'SDK link in runtime: {path}')
        aliases = library_aliases(build, TRIPLE)
        loader_checked = verify_core_loader(build, TRIPLE, installed_later)
        mesa = verify_mesa_runtime(build, os.environ.get('OPENWAVE_MESA_RECORD', SYSROOT / 'usr/share/openwave/build/mesa.json'))
        record_path = build / MESA_RECORD
        if record_path.is_symlink():
            raise RuntimeError('Refusing symlinked graphics build record')
        record_path.write_text(json.dumps(mesa, indent=2) + '\n')
        record_path.chmod(0o644)
        report = {'graphics_verified': True, 'loader_aliases': aliases, 'loader_checked': loader_checked, 'target': TRIPLE,
                  'unavailable_base_files': missing_programs, 'unavailable_bundles': unavailable_bundles, 'elf_files': len(scanned),
                  'bytes': sum(p.stat().st_size for p in files(build) if not p.is_symlink()),
                  'rpath_fixes': RPATH_FIXES, 'qml_modules': sorted(QML), 'qt_plugins': sorted(PLUGINS)}
        Path(os.environ.get('OPENWAVE_ROOTFS_REPORT', ROOT / 'out/rootfs-manifest.json')).write_text(json.dumps(report, indent=2) + '\n')
        name = 'rootfs-previous-' + uuid.uuid4().hex
        backup = RUNTIME.parent / ('.' + name)
        if RUNTIME.exists():
            RUNTIME.rename(backup)
        build.rename(RUNTIME)
        if backup.exists():
            shutil.move(str(backup), str(ROOT / 'out' / name))
        print(f'Runtime tree: {RUNTIME}, {report["bytes"] / 1048576:.1f} MiB; {len(scanned)} ELF files checked')
    except BaseException:
        shutil.rmtree(build)
        raise


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', type=Path, default=RUNTIME)
    parser.add_argument('--normalize-trusted-metadata', type=Path,
                        help='normalize the fixed appd config path in a candidate tree')
    args = parser.parse_args()
    if args.normalize_trusted_metadata:
        normalize_trusted_metadata(args.normalize_trusted_metadata)
        print(f'Normalized trusted appd metadata in {args.normalize_trusted_metadata}')
        raise SystemExit(0)
    if not args.base.exists():
        raise SystemExit('Specify --base fakeroot for the first runtime migration')
    assemble(args.base.resolve())
