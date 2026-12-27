#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

SKIPPED_DIRECTORIES = {'.git'}
SKIPPED_FILES = {'.wraplock'}
CLEAN_ENVIRONMENT = ('CC', 'CXX', 'AR', 'AS', 'LD', 'NM', 'RANLIB', 'STRIP', 'CFLAGS', 'CXXFLAGS',
                     'CPPFLAGS', 'LDFLAGS', 'CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH',
                     'CMAKE_TOOLCHAIN_FILE', 'CMAKE_PREFIX_PATH', 'PKG_CONFIG_PATH',
                     'PKG_CONFIG_PATH_FOR_BUILD', 'PKG_CONFIG_SYSROOT_DIR', 'PKG_CONFIG_LIBDIR', 'LLVM', 'DESTDIR',
                     'LD_LIBRARY_PATH')


def file_digest(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def source_files(root):
    for directory, names, files in os.walk(root):
        names[:] = [name for name in names if name not in SKIPPED_DIRECTORIES]
        for name in files:
            if name in SKIPPED_FILES:
                continue
            path = Path(directory, name)
            if path.exists():
                yield path


def tree_manifest(root):
    entries = {}
    for directory, names, files in os.walk(root):
        for name in names + files:
            path = Path(directory, name)
            relative = path.relative_to(root).as_posix()
            if path.is_symlink():
                entries[relative] = {'type': 'symlink', 'target': os.readlink(path)}
            elif path.is_dir():
                entries[relative] = {'type': 'dir', 'mode': path.stat().st_mode & 0o7777}
            else:
                status = path.stat()
                entries[relative] = {'type': 'file', 'size': status.st_size,
                                     'mode': status.st_mode & 0o7777,
                                     'sha256': file_digest(path)}
    return entries


def read_json(path):
    try:
        return json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return None


def write_if_changed(path, text):
    path = Path(path)
    if path.is_file() and path.read_text() == text:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + '.partial')
    temporary.write_text(text)
    os.replace(temporary, path)
    return True


def run(command, log, cwd=None, env=None):
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, 'ab') as stream:
        stream.write(('+ ' + ' '.join(str(part) for part in command) + '\n').encode())
        stream.flush()
        result = subprocess.run([str(part) for part in command], cwd=cwd, env=env,
                                stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode:
        tail = log.read_bytes().decode(errors='replace').splitlines()[-40:]
        sys.stderr.write('\n'.join(tail) + '\n')
        raise SystemExit(f'{command[0]} failed ({result.returncode}); full log: {log}')


def is_object(path):
    """make would take an object left in the source tree as up to date, whatever it was compiled for."""
    if path.suffix not in ('.o', '.lo'):
        return False
    with open(path, 'rb') as stream:
        head = stream.read(64)
    return head.startswith(b'\x7fELF') or b'libtool object file' in head


def sync_tree(source, destination, record):
    destination.mkdir(parents=True, exist_ok=True)
    previous = set(read_json(record) or [])
    current = set()
    for path in source_files(source):
        if is_object(path):
            continue
        relative = path.relative_to(source).as_posix()
        current.add(relative)
        target = destination / relative
        status = path.lstat()
        if target.is_symlink() or target.exists():
            existing = target.lstat()
            if existing.st_size == status.st_size and int(existing.st_mtime) == int(status.st_mtime):
                continue
            if target.is_dir() and not target.is_symlink():
                shutil.rmtree(target)
            else:
                target.unlink()
        target.parent.mkdir(parents=True, exist_ok=True)
        if path.is_symlink():
            os.symlink(os.readlink(path), target)
        else:
            shutil.copy2(path, target)
    for relative in previous - current:
        stale = destination / relative
        if stale.is_file() or stale.is_symlink():
            stale.unlink()
    write_if_changed(record, json.dumps(sorted(current)))


def seed_files(seeds, source):
    for item in seeds:
        origin, _, relative = item.partition('=')
        target = Path(source) / relative
        content = Path(origin).read_bytes()
        if not target.is_file() or target.read_bytes() != content:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)


def signature(arguments):
    digest = hashlib.sha256()
    parts = [arguments.kind, str(arguments.source), arguments.prefix,
             str(arguments.toolchain_file), str(arguments.copy_source),
             json.dumps(arguments.env), json.dumps(arguments.configure_arg),
             json.dumps(arguments.install_arg), json.dumps(arguments.build_arg)] + ([arguments.generator] if arguments.generator != 'Ninja' else [])
    for part in parts:
        digest.update(part.encode() + b'\0')
    for path in [arguments.toolchain_file] + list(arguments.input):
        if path and Path(path).is_file():
            digest.update(file_digest(path).encode())
    return digest.hexdigest()


def environment(arguments, expand):
    result = {key: value for key, value in os.environ.items() if key not in CLEAN_ENVIRONMENT}
    for item in arguments.env:
        key, _, value = expand(item).partition('=')
        result[key] = value
    # In a cross build meson looks for build-machine tools in this variable only.
    if arguments.kind == 'meson' and 'PKG_CONFIG_PATH' in result:
        result.setdefault('PKG_CONFIG_PATH_FOR_BUILD', result['PKG_CONFIG_PATH'])
    return result


def make_expander(arguments, work, source):
    values = {'@DESTDIR@': str(work / 'destdir'), '@WORK@': str(work), '@SOURCE@': str(source),
              '@PATH@': os.environ.get('PATH', '')}

    def expand(text):
        for key, value in values.items():
            text = text.replace(key, value)
        if '@BUILD@' in text:
            guess = Path(source) / 'scripts' / 'config.guess'
            result = subprocess.run([str(guess)], capture_output=True, text=True, check=True)
            text = text.replace('@BUILD@', result.stdout.strip())
        return text

    return expand


def drop_computed_features(cache, configure_args):
    if not cache.is_file():
        return
    given = {item[2:].split('=', 1)[0].split(':', 1)[0] for item in configure_args if item.startswith('-D')}
    kept = []
    for line in cache.read_text().splitlines():
        name = line.split('=', 1)[0].split(':', 1)[0]
        if name.startswith(('FEATURE_', 'QT_FEATURE_')) and name not in given:
            while kept and kept[-1].startswith('//'):
                kept.pop()
            continue
        kept.append(line)
    cache.write_text('\n'.join(kept) + '\n')


def configure(arguments, work, source, env, log, expand):
    build = work / 'build'
    configure_args = [expand(item) for item in arguments.configure_arg]
    if arguments.kind == 'cmake':
        command = ['cmake', '-S', source, '-B', build, '-G', arguments.generator,
                   f'-DCMAKE_INSTALL_PREFIX={arguments.prefix}']
        if arguments.toolchain_file:
            command.append(f'-DCMAKE_TOOLCHAIN_FILE={arguments.toolchain_file}')
        run(command + configure_args, log, env=env)
    elif arguments.kind == 'meson':
        command = ['meson', 'setup', build, source, f'--prefix={arguments.prefix}']
        if arguments.toolchain_file:
            command.append(f'--cross-file={arguments.toolchain_file}')
        run(command + configure_args, log, env=env)
    elif arguments.kind == 'autotools':
        build = build_directory(arguments, work, source)
        build.mkdir(parents=True, exist_ok=True)
        run([source / arguments.configure_script, f'--prefix={arguments.prefix}'] + configure_args,
            log, cwd=build, env=env)


def build_directory(arguments, work, source):
    if arguments.kind == 'make':
        return source
    if arguments.kind == 'autotools' and arguments.copy_source:
        return source
    return work / 'build'


def build_and_install(arguments, work, source, env, log, expand):
    build = build_directory(arguments, work, source)
    jobs = str(arguments.jobs)
    destdir = work / 'destdir'
    if destdir.exists():
        shutil.rmtree(destdir)
    destdir.mkdir(parents=True)
    build_args = [expand(item) for item in arguments.build_arg]
    install_args = [expand(item) for item in arguments.install_arg]
    install_env = dict(env, DESTDIR=str(destdir))
    if arguments.kind == 'cmake' and arguments.generator != 'Ninja':
        if not arguments.no_build:
            run(['cmake', '--build', build, '--parallel', jobs] + (['--'] + build_args if build_args else []), log, env=env)
        if not arguments.skip_install:
            run(['cmake', '--install', build] + install_args, log, env=install_env)
    elif arguments.kind in ('cmake', 'meson'):
        if not arguments.no_build:
            run(['ninja', '-C', build, '-j', jobs] + build_args, log, env=env)
        if not arguments.skip_install:
            run(['ninja', '-C', build, 'install'] + install_args, log, env=install_env)
    else:
        if not arguments.no_build:
            targets = arguments.build_target
            run(['make', '-C', build, '-j', jobs] + targets + build_args, log, env=env)
        destdir_args = [f'DESTDIR={destdir}'] if arguments.destdir_variable else []
        if not arguments.skip_install:
            run(['make', '-C', build] + (arguments.install_target or ['install']) + destdir_args + install_args,
                log, env=env)
    for item in arguments.install_file:
        origin, _, relative = expand(item).partition('=')
        origin = Path(origin) if Path(origin).is_absolute() else Path(build) / origin
        target = destdir / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(origin, target)
    for item in arguments.symlink:
        relative, _, destination = expand(item).partition('=')
        link = destdir / relative
        link.parent.mkdir(parents=True, exist_ok=True)
        link.unlink(missing_ok=True)
        link.symlink_to(destination)
    for relative in arguments.remove:
        (destdir / relative).unlink(missing_ok=True)
    for item in arguments.create_if_missing:
        relative, _, text = item.partition('=')
        target = destdir / relative
        if not target.exists():
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text + '\n')
    if arguments.relocatable:
        nested = destdir / str(arguments.prefix).lstrip('/')
        if nested.is_dir():
            moved = destdir.with_name('destdir-relocated')
            if moved.exists():
                shutil.rmtree(moved)
            nested.rename(moved)
            shutil.rmtree(destdir)
            moved.rename(destdir)
    return destdir


def foreign_files(manifest_dir, name):
    owners = {}
    for path in sorted(Path(manifest_dir).glob('*.json')):
        if path.stem == name:
            continue
        record = read_json(path) or {}
        for relative, entry in record.get('files', {}).items():
            if entry['type'] != 'dir':
                owners[relative] = (path.stem, entry)
    return owners


def foreign_directories(manifest_dir, name):
    modes = {}
    for path in sorted(Path(manifest_dir).glob('*.json')):
        if path.stem == name:
            continue
        for relative, entry in (read_json(path) or {}).get('files', {}).items():
            if entry['type'] == 'dir':
                modes.setdefault(relative, set()).add(entry['mode'])
    return modes


def reconcile_directories(files, install_root, shared):
    changed = 0
    for relative, entry in sorted(files.items()):
        if entry['type'] != 'dir':
            continue
        target = install_root / relative
        if target.is_symlink() or not target.is_dir():
            continue
        if shared.get(relative, {entry['mode']}) - {entry['mode']}:
            continue
        if target.stat().st_mode & 0o7777 != entry['mode']:
            target.chmod(entry['mode'])
            changed += 1
    return changed


def check_conflicts(files, owners, allowed):
    conflicts = []
    for relative, entry in files.items():
        if entry['type'] == 'dir' or relative not in owners:
            continue
        owner, other = owners[relative]
        if other == entry:
            continue
        conflicts.append(f'{relative} (owned by {owner})')
    if conflicts and not allowed:
        sys.stderr.write('install would overwrite files owned by other packages:\n')
        for line in conflicts[:20]:
            sys.stderr.write('  ' + line + '\n')
        raise SystemExit(1)


def retract(previous_files, install_root, owners):
    for relative in sorted(previous_files):
        entry = previous_files[relative]
        if entry['type'] == 'dir' or relative in owners:
            continue
        installed = install_root / relative
        if installed.is_symlink() or installed.is_file():
            installed.unlink()


def merge(destdir, install_root, files, previous_files, owners):
    install_root.mkdir(parents=True, exist_ok=True)
    for relative in sorted(previous_files):
        if relative in files or relative in owners:
            continue
        entry = previous_files[relative]
        stale = install_root / relative
        if entry['type'] != 'dir' and (stale.is_symlink() or stale.is_file()):
            stale.unlink()
    for relative, entry in sorted(files.items()):
        source = destdir / relative
        target = install_root / relative
        if entry['type'] == 'dir':
            created = not target.exists()
            target.mkdir(parents=True, exist_ok=True)
            if created:
                target.chmod(entry['mode'])
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        if target.is_symlink() or target.is_file():
            target.unlink()
        if entry['type'] == 'symlink':
            os.symlink(entry['target'], target)
        else:
            shutil.copy2(source, target)


UNSAFE_DEPFILE_CHARACTERS = set('^\n\r\t')


def depfile_safe(path):
    return not (set(path) & UNSAFE_DEPFILE_CHARACTERS)


def escape_depfile(path):
    return path.replace('$', '$$').replace(' ', '\\ ').replace('#', '\\#')


def write_depfile(arguments):
    lines = []
    if arguments.depfile_mode == 'walk':
        relative = [arguments.source / root for root in arguments.depfile_root if not Path(root).is_absolute()]
        extra = [Path(root) for root in arguments.depfile_root if Path(root).is_absolute()]
        roots = (relative or [arguments.source]) + extra
        for root in roots:
            if root.is_dir():
                lines += [str(path) for path in source_files(root)]
            elif root.is_file():
                lines.append(str(root))
        lines.sort()
    lines += [str(Path(path)) for path in arguments.input]
    escaped = ' '.join(escape_depfile(line) for line in lines if depfile_safe(line))
    write_if_changed(arguments.depfile, f'{arguments.stamp}: {escaped}\n')


def main():
    os.umask(0o022)
    parser = argparse.ArgumentParser()
    parser.add_argument('--kind', required=True)
    parser.add_argument('--name', required=True)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--work', required=True, type=Path)
    parser.add_argument('--install-root', required=True, type=Path)
    parser.add_argument('--prefix', default='/usr')
    parser.add_argument('--stamp', required=True)
    parser.add_argument('--manifest', required=True)
    parser.add_argument('--manifest-dir', required=True, type=Path)
    parser.add_argument('--depfile', required=True)
    parser.add_argument('--depfile-mode', choices=('walk', 'none'), default='walk')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--toolchain-file', default='')
    parser.add_argument('--copy-source', action='store_true')
    parser.add_argument('--in-place', action='store_true')
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--configure-only', action='store_true')
    parser.add_argument('--build-target', action='append', default=[])
    parser.add_argument('--install-target', action='append', default=[])
    parser.add_argument('--configure-script', default='configure')
    parser.add_argument('--provides', action='append', default=[])
    parser.add_argument('--no-destdir-variable', dest='destdir_variable', action='store_false')
    parser.add_argument('--depfile-root', action='append', default=[])
    parser.add_argument('--create-if-missing', action='append', default=[])
    parser.add_argument('--allow-overwrite', action='store_true')
    parser.add_argument('--private-root', action='store_true')
    parser.add_argument('--relocatable', action='store_true')
    parser.add_argument('--keep-build', action='store_true')
    parser.add_argument('--env', action='append', default=[])
    parser.add_argument('--configure-arg', action='append', default=[])
    parser.add_argument('--build-arg', action='append', default=[])
    parser.add_argument('--install-arg', action='append', default=[])
    parser.add_argument('--input', action='append', default=[])
    parser.add_argument('--seed', action='append', default=[])
    parser.add_argument('--skip-install', action='store_true')
    parser.add_argument('--generator', default='Ninja')
    parser.add_argument('--install-file', action='append', default=[])
    parser.add_argument('--remove', action='append', default=[])
    parser.add_argument('--symlink', action='append', default=[])
    arguments = parser.parse_args()

    if not arguments.source.is_dir():
        raise SystemExit(f'source directory missing: {arguments.source}')
    if arguments.kind == 'autotools' and not (arguments.source / arguments.configure_script).is_file():
        raise SystemExit(f'configure script missing: {arguments.source}/{arguments.configure_script}')

    work = arguments.work
    work.mkdir(parents=True, exist_ok=True)
    log = work / 'external_build.log'
    source = arguments.source
    if (arguments.kind == 'make' or arguments.copy_source) and not arguments.in_place:
        source = work / 'src'
        sync_tree(arguments.source, source, work / 'src.files.json')
        seed_files(arguments.seed, source)
    expand = make_expander(arguments, work, source)
    env = environment(arguments, expand)

    sig = signature(arguments)
    signature_file = work / 'configure.signature'
    if arguments.kind in ('cmake', 'meson', 'autotools'):
        stale = not signature_file.is_file() or signature_file.read_text() != sig
        if stale:
            retract((read_json(arguments.manifest) or {}).get('files', {}), arguments.install_root,
                    ({} if arguments.private_root else foreign_files(arguments.manifest_dir, arguments.name)))
            if arguments.keep_build:
                drop_computed_features(work / 'build' / 'CMakeCache.txt', arguments.configure_arg)
            else:
                shutil.rmtree(work / 'build', ignore_errors=True)
            configure(arguments, work, source, env, log, expand)
            signature_file.write_text(sig)

    if arguments.configure_only:
        print(f'{arguments.name}: configured')
        return

    destdir = build_and_install(arguments, work, source, env, log, expand)
    files = tree_manifest(destdir)
    owners = ({} if arguments.private_root else foreign_files(arguments.manifest_dir, arguments.name))
    check_conflicts(files, owners, arguments.allow_overwrite)

    previous = read_json(arguments.manifest) or {}
    previous_files = previous.get('files', {})
    record = {'name': arguments.name, 'kind': arguments.kind, 'files': files}
    changed = previous_files != files or not Path(arguments.stamp).is_file()
    if previous_files != files:
        merge(destdir, arguments.install_root, files, previous_files, owners)
    elif not all((arguments.install_root / relative).exists() or
                 (arguments.install_root / relative).is_symlink()
                 for relative, entry in files.items() if entry['type'] != 'dir'):
        merge(destdir, arguments.install_root, files, previous_files, owners)
        changed = True
    reconcile_directories(files, arguments.install_root,
                          {} if arguments.private_root else foreign_directories(arguments.manifest_dir, arguments.name))
    absent = [relative for relative in arguments.provides
              if relative not in files and not (arguments.install_root / relative).exists()]
    if absent:
        raise SystemExit(f'{arguments.name} did not provide: ' + ', '.join(absent))
    write_if_changed(arguments.manifest, json.dumps(record, indent=1, sort_keys=True) + '\n')
    write_if_changed(arguments.stamp, hashlib.sha256(
        json.dumps(files, sort_keys=True).encode()).hexdigest() + '\n')
    write_depfile(arguments)
    print(f'{arguments.name}: {len(files)} entries {"installed" if changed else "unchanged"}')


if __name__ == '__main__':
    main()
