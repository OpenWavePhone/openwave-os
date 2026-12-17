import argparse
import fnmatch
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path


def write_if_changed(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    return True


def escape(path):
    return str(path).replace(' ', '\\ ')


def write_depfile(target, depfile, paths):
    write_if_changed(depfile, f'{target}: ' + ' '.join(escape(path) for path in paths) + '\n')


def same_content(first, second):
    if first.is_symlink() or second.is_symlink():
        return first.is_symlink() and second.is_symlink() and os.readlink(first) == os.readlink(second)
    return first.stat().st_size == second.stat().st_size and first.read_bytes() == second.read_bytes()


def entry_parts(entry):
    directory, _, subdirectory = entry.partition(':')
    return Path(directory), subdirectory


def walk_entry(directory, subdirectory, excludes):
    top = directory / subdirectory if subdirectory else directory
    if not top.is_dir():
        raise SystemExit(f'{top} is not a directory')
    for current, dirs, names in os.walk(top):
        relative_dir = Path(current).relative_to(top)
        kept = []
        for name in sorted(dirs):
            path = Path(current) / name
            relative = (relative_dir / name).as_posix()
            if any(fnmatch.fnmatch(relative, pattern) for pattern in excludes):
                continue
            if path.is_symlink():
                yield path, relative_dir / name, True
            else:
                kept.append(name)
                yield path, relative_dir / name, True
        dirs[:] = kept
        for name in sorted(names):
            relative = (relative_dir / name).as_posix()
            if any(fnmatch.fnmatch(relative, pattern) for pattern in excludes):
                continue
            yield Path(current) / name, relative_dir / name, False


def merge(arguments):
    output = Path(arguments.output)
    if output.exists() or output.is_symlink():
        shutil.rmtree(output)
    output.mkdir(parents=True)
    owners = {}
    inputs = []
    digest = hashlib.sha256()
    for entry in arguments.entry:
        directory, subdirectory = entry_parts(entry)
        for source, relative, is_dir in walk_entry(directory, subdirectory, arguments.exclude):
            target = output / relative
            if is_dir and not source.is_symlink():
                if not target.exists():
                    target.mkdir(parents=True)
                    shutil.copystat(source, target, follow_symlinks=False)
                continue
            if target.exists() or target.is_symlink():
                if not same_content(source, target):
                    raise SystemExit(f'{relative} differs between {owners[relative]} and {entry}')
                inputs.append(source)
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            if source.is_symlink():
                target.symlink_to(os.readlink(source))
            else:
                shutil.copy2(source, target)
            owners[relative] = entry
            inputs.append(source)
            digest.update(relative.as_posix().encode() + b'\0')
            digest.update(os.readlink(source).encode() if source.is_symlink() else source.read_bytes())
    write_depfile(arguments.stamp, arguments.depfile, inputs)
    write_if_changed(arguments.stamp, digest.hexdigest() + '\n')


def tree_files(root):
    found = []
    for current, dirs, names in os.walk(root):
        for name in names:
            found.append(Path(current) / name)
        for name in dirs:
            path = Path(current) / name
            if path.is_symlink():
                found.append(path)
    return found


def harden(root):
    changed = 0
    for current, dirs, names in os.walk(root):
        for name in dirs + names:
            path = Path(current) / name
            if path.is_symlink():
                continue
            mode = path.stat().st_mode & 0o7777
            if mode & 0o022 and not mode & 0o1000:
                path.chmod(mode & ~0o022)
                changed += 1
    return changed


def assemble(arguments):
    root = Path(arguments.root).resolve()
    output = Path(arguments.output).resolve()
    report = Path(arguments.report).resolve()
    base = Path(arguments.base).resolve()
    if not base.is_dir():
        raise SystemExit(f'base tree {base} is missing')
    if output.exists() or output.is_symlink():
        shutil.rmtree(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    report.parent.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ)
    environment.update({
        'OPENWAVE_SDK': str(Path(arguments.sdk).resolve()),
        'OPENWAVE_TARGET_TRIPLE': arguments.triple,
        'OPENWAVE_SYSROOT': str(Path(arguments.sysroot).resolve()),
        'OPENWAVE_RUNTIME_STAGE': str(Path(arguments.stage).resolve()),
        'OPENWAVE_ROOTFS': str(output),
        'OPENWAVE_ROOTFS_REPORT': str(report),
        'OPENWAVE_MESA_RECORD': str(Path(arguments.mesa_record).resolve()),
    })
    subprocess.run([sys.executable, '-B', str(root / 'scripts/assemble-openwave-rootfs.py'), '--base', str(base)],
                   check=True, env=environment, stdin=subprocess.DEVNULL, cwd=root)
    hardened = harden(output)
    leftovers = sorted(path.name for path in output.parent.iterdir() if path.name.startswith('.rootfs-'))
    if leftovers:
        raise SystemExit(f'assembly left temporary trees behind: {leftovers}')
    inputs = [path for path in tree_files(base) if path.is_file() and not path.is_symlink() and not set(str(path)) & set('^\n\r\t')]
    for pattern in arguments.input_glob:
        inputs.extend(sorted(Path().glob(pattern)))
    write_depfile(arguments.stamp, arguments.depfile, inputs)
    summary = json.loads(report.read_text())
    write_if_changed(arguments.stamp, json.dumps({'bytes': summary['bytes'], 'elf_files': summary['elf_files'], 'hardened': hardened}) + '\n')


def mesa_record(arguments):
    sysroot = Path(arguments.sysroot)
    build = Path(arguments.build)
    patches = Path(arguments.patches)
    options = {item['name']: item['value'] for item in json.loads((build / 'meson-info/intro-buildoptions.json').read_text())}
    if 'wayland' not in options['platforms'] or 'bind-wayland-display' not in options['legacy-wayland']:
        raise SystemExit('Mesa was not configured with the Wayland platform and bind-wayland-display')
    record = {'platforms': options['platforms'], 'drivers': options['gallium-drivers'], 'bind_wayland_display': True,
              'libraries': {},
              'patches': {patch.name: hashlib.sha256(patch.read_bytes()).hexdigest()
                          for patch in sorted(patches.glob('*.patch'))}}
    inputs = []
    for name in ('libEGL.so.1', 'libGLESv2.so.2', 'libgbm.so.1'):
        candidates = [sysroot / kind / name for kind in ('usr/lib64', 'usr/lib')]
        library = next((path for path in candidates if path.is_file()), None)
        if library is None:
            raise SystemExit(f'{name} is not installed in {sysroot}')
        record['libraries'][str(library.relative_to(sysroot))] = hashlib.sha256(library.read_bytes()).hexdigest()
        inputs.append(library)
    inputs.extend(sorted(patches.glob('*.patch')))
    write_if_changed(arguments.output, json.dumps(record, indent=2) + '\n')
    write_depfile(arguments.output, arguments.depfile, inputs)


def main():
    os.umask(0o022)
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    command = commands.add_parser('merge')
    command.add_argument('--output', required=True)
    command.add_argument('--entry', action='append', default=[])
    command.add_argument('--exclude', action='append', default=[])
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('assemble')
    command.add_argument('--root', required=True)
    command.add_argument('--base', required=True)
    command.add_argument('--stage', required=True)
    command.add_argument('--sysroot', required=True)
    command.add_argument('--sdk', required=True)
    command.add_argument('--triple', required=True)
    command.add_argument('--mesa-record', required=True)
    command.add_argument('--output', required=True)
    command.add_argument('--report', required=True)
    command.add_argument('--input-glob', action='append', default=[])
    command.add_argument('--depfile', required=True)
    command.add_argument('--stamp', required=True)
    command = commands.add_parser('mesa-record')
    command.add_argument('--sysroot', required=True)
    command.add_argument('--build', required=True)
    command.add_argument('--patches', required=True)
    command.add_argument('--output', required=True)
    command.add_argument('--depfile', required=True)
    arguments = parser.parse_args()
    {'merge': merge, 'assemble': assemble, 'mesa-record': mesa_record}[arguments.command](arguments)


if __name__ == '__main__':
    main()
