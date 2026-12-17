import fnmatch
import gzip
import hashlib
import json
import os
import re
from pathlib import Path

from . import repos

SCHEMA = 1
DEFAULT_CONFIG = Path(__file__).with_name('discovery.json')


class ScanError(Exception):
    pass


def load_config(path=None):
    with open(path or DEFAULT_CONFIG) as stream:
        return json.load(stream)


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def dump_json(value):
    return (json.dumps(value, indent=1, sort_keys=True) + '\n').encode()


def write_if_changed(path, data):
    path = Path(path)
    try:
        if path.read_bytes() == data:
            return False
    except OSError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + '.tmp%d' % os.getpid())
    temp.write_bytes(data)
    os.replace(temp, path)
    return True


def read_json(path):
    try:
        with open(path) as stream:
            return json.load(stream)
    except FileNotFoundError:
        return None
    except (OSError, ValueError):
        raise ScanError('%s is unreadable' % path)


def module_names(text, marker):
    pattern = re.compile(r'^\s*%s\(\s*"([^"]+)"\s*\)\s*\{' % re.escape(marker), re.MULTILINE)
    stripped = '\n'.join(line for line in text.split('\n') if not line.lstrip().startswith('#'))
    return pattern.findall(stripped)


def label_for(directory, name):
    return '//%s:%s' % (directory, name) if directory else '//:%s' % name


class ScanResult:
    def __init__(self):
        self.messages = []
        self.warnings = []
        self.errors = []
        self.log = []
        self.registry_changed = False
        self.written = []
        self.modules = {}
        self.registry_digest = ''
        self.build_files_digest = ''
        self.manifests_digest = ''
        self.revisions = {}
        self.build_file_repos = {}
        self.structural_change = False
        self.cache_reset = False


class Scanner:
    def __init__(self, root, out_dir, config=None, rescan=False, workers=None):
        self.root = Path(root).resolve()
        self.out = Path(out_dir)
        self.discovery = self.out / 'discovery'
        self.config = config or load_config()
        self.rescan = rescan
        self.workers = workers or self.config.get('git_workers', 8)
        self.ignore_names = set(self.config['ignore_names'])
        self.ignore_paths = tuple(self.config['ignore_paths'])
        self.repo_only = tuple(self.config['repo_only'])
        self.allow_generated = tuple(self.config.get('allow_generated', []))
        self.marker = self.config['module_marker']
        self.build_names = set(self.config['build_file_names'])
        self.build_suffixes = tuple(self.config['build_file_suffixes'])
        self.watched = set(self.config.get('watched_files', []))
        self.extensions = tuple(self.config.get('source_extensions', []))
        self.ignore_globs = tuple(self.config.get('ignore_globs', []))

    def ignored(self, relpath):
        if relpath in self.allow_generated or any(relpath.startswith(a + '/') for a in self.allow_generated):
            return False
        if os.path.basename(relpath) in self.ignore_names:
            return True
        for item in self.ignore_paths:
            if relpath == item or relpath.startswith(item + '/'):
                return True
        return False

    def ignored_file(self, relpath):
        if self.ignored(relpath):
            return True
        name = os.path.basename(relpath)
        return any(fnmatch.fnmatch(name, glob) for glob in self.ignore_globs)

    def is_repo_only(self, relpath):
        return any(relpath == item or relpath.startswith(item + '/') for item in self.repo_only)

    def load_cache(self, result):
        if self.rescan:
            return {'schema': SCHEMA, 'dirs': {}, 'hashes': {}}
        try:
            cache = read_json(self.discovery / 'scan_cache.json')
        except ScanError:
            cache = None
            result.warnings.append('Discovery cache is corrupted; rebuilding it.')
            result.cache_reset = True
        if not isinstance(cache, dict) or cache.get('schema') != SCHEMA \
                or not isinstance(cache.get('dirs'), dict) or not isinstance(cache.get('hashes'), dict):
            if cache is not None:
                result.warnings.append('Discovery cache is invalid; rebuilding it.')
                result.cache_reset = True
            cache = {'schema': SCHEMA, 'dirs': {}, 'hashes': {}}
        return cache

    def load_previous(self, result):
        previous = {}
        for name in ('source_inventory.json', 'repository_inventory.json'):
            try:
                value = read_json(self.discovery / name)
            except ScanError:
                value = None
                result.warnings.append('%s is corrupted; ignoring it.' % name)
            previous[name] = value if isinstance(value, dict) else None
        files = {}
        try:
            with gzip.open(self.discovery / 'source_files.json.gz', 'rt') as stream:
                loaded = json.load(stream)
            if isinstance(loaded, dict):
                files = loaded
        except FileNotFoundError:
            pass
        except (OSError, ValueError, EOFError):
            result.warnings.append('source_files.json.gz is corrupted; ignoring it.')
        previous['files'] = files
        return previous

    def walk(self, cache):
        dirs = cache['dirs']
        found_repos = []
        plain_files = {}
        seen_dirs = {}
        stack = [('', False)]
        while stack:
            rel, in_repo = stack.pop()
            path = self.root / rel if rel else self.root
            try:
                mtime = os.stat(path).st_mtime_ns
            except OSError:
                continue
            entry = dirs.get(rel)
            needs_files = not in_repo
            if entry is None or entry['m'] != mtime or (needs_files and entry['f'] is None and not entry['g']):
                subdirs = []
                files = []
                git_kind = None
                try:
                    with os.scandir(path) as scan:
                        for item in scan:
                            if item.name == '.git':
                                git_kind = repos.classify(path)
                                continue
                            if item.is_dir(follow_symlinks=False):
                                subdirs.append(item.name)
                            else:
                                files.append(item.name)
                except OSError:
                    continue
                entry = {'m': mtime, 'd': sorted(subdirs), 'g': git_kind,
                         'f': sorted(files) if needs_files and not git_kind else None}
            seen_dirs[rel] = entry
            repo_here = entry['g']
            if repo_here:
                found_repos.append((rel or '.', repo_here))
                in_repo = True
                if rel and self.is_repo_only(rel):
                    continue
            if not in_repo and entry['f']:
                for name in entry['f']:
                    file_rel = '%s/%s' % (rel, name) if rel else name
                    if not self.ignored_file(file_rel):
                        plain_files[file_rel] = True
            for name in entry['d']:
                child = '%s/%s' % (rel, name) if rel else name
                if self.ignored(child):
                    continue
                stack.append((child, in_repo))
        cache['dirs'] = seen_dirs
        return sorted(found_repos), sorted(plain_files)

    def hash_build_file(self, rel, cache, result):
        path = self.root / rel
        try:
            stat = os.stat(path)
        except OSError:
            return None
        cached = cache['hashes'].get(rel)
        if cached and cached[0] == stat.st_size and cached[1] == stat.st_mtime_ns and len(cached) == 4:
            return cached
        digest = sha256_file(path)
        names = []
        if os.path.basename(rel) == 'BUILD.gn':
            try:
                names = module_names(path.read_text(errors='replace'), self.marker)
            except OSError:
                names = []
        entry = [stat.st_size, stat.st_mtime_ns, digest, names]
        cache['hashes'][rel] = entry
        return entry

    def is_build_file(self, rel):
        name = os.path.basename(rel)
        return name in self.build_names or name.endswith(self.build_suffixes) or rel in self.watched

    def scan(self, progress=None):
        notify = progress or (lambda phase: None)
        result = ScanResult()
        self.discovery.mkdir(parents=True, exist_ok=True)
        cache = self.load_cache(result)
        previous = self.load_previous(result)
        repo_list, plain_files = self.walk(cache)
        notify('repositories')
        repositories = [repos.Repository(rel, kind) for rel, kind in repo_list]
        repos.inspect_all(self.root, repositories, self.repo_only, self.workers)
        for repo in repositories:
            if repo.error:
                result.errors.append(repo.error)
        repo_tool_root = repos.find_repo_tool_root(self.root)

        repo_paths = {repo.relpath for repo in repositories}
        notify('files')
        all_files = {}
        for repo in repositories:
            if repo.files is None:
                continue
            prefix = '' if repo.relpath == '.' else repo.relpath + '/'
            names = []
            for name in repo.files:
                rel = prefix + name
                if rel in repo_paths or name.endswith('/') or self.ignored_file(rel):
                    continue
                names.append(rel)
            all_files[repo.relpath] = sorted(names)
        if plain_files:
            all_files['(plain)'] = plain_files

        build_files = {}
        owners = {}
        for owner, names in all_files.items():
            for rel in names:
                if self.is_build_file(rel):
                    owners[rel] = owner
                    build_files[rel] = None
        for rel in sorted(build_files):
            entry = self.hash_build_file(rel, cache, result)
            if entry is None:
                result.errors.append('%s is listed but missing from the source tree' % rel)
                del build_files[rel]
            else:
                build_files[rel] = entry
        cache['hashes'] = {key: value for key, value in cache['hashes'].items() if key in build_files}

        modules = {}
        for rel in sorted(build_files):
            if os.path.basename(rel) != 'BUILD.gn':
                continue
            directory = os.path.dirname(rel)
            for name in build_files[rel][3]:
                label = label_for(directory, name)
                if label in modules:
                    result.errors.append('Duplicate module registration: %s in %s' % (label, rel))
                    continue
                modules[label] = {'file': rel, 'name': name, 'path': directory}

        manifests = {}
        if repo_tool_root:
            manifest_dir = repo_tool_root / '.repo'
            for candidate in [manifest_dir / 'manifest.xml', *sorted((manifest_dir / 'manifests').glob('*.xml'))]:
                if candidate.is_file():
                    manifests[str(candidate.relative_to(repo_tool_root))] = sha256_file(candidate)

        source_inventory = {
            'schema': SCHEMA,
            'build_files': {rel: build_files[rel][2] for rel in sorted(build_files)},
            'manifests': manifests,
            'modules': {label: modules[label] for label in sorted(modules)},
            'repositories': {},
        }
        repository_inventory = {'schema': SCHEMA, 'repo_tool': bool(repo_tool_root), 'repositories': {}}
        for repo in repositories:
            files = all_files.get(repo.relpath)
            if files is not None:
                joined = '\0'.join(files).encode('utf-8', 'surrogateescape')
                source_inventory['repositories'][repo.relpath] = {
                    'file_count': len(files), 'files_digest': sha256_bytes(joined)}
            repository_inventory['repositories'][repo.relpath] = repo.describe()
        if '(plain)' in all_files:
            joined = '\0'.join(all_files['(plain)']).encode('utf-8', 'surrogateescape')
            source_inventory['repositories']['(plain)'] = {
                'file_count': len(all_files['(plain)']), 'files_digest': sha256_bytes(joined)}

        registry = self.render_registry(modules)
        result.modules = modules
        result.registry_digest = sha256_bytes(registry)
        result.build_files_digest = sha256_bytes(dump_json(source_inventory['build_files']))
        result.manifests_digest = sha256_bytes(dump_json(manifests))
        result.revisions = {repo.relpath: '%s %s' % (repo.head, repo.branch) for repo in repositories}
        result.build_file_repos = {rel: owners[rel] for rel in build_files}

        self.report_changes(result, previous, source_inventory, repository_inventory,
                            modules, all_files, repositories)

        write = lambda path, data: write_if_changed(path, data)
        if write(self.discovery / 'module_registry.gni', registry):
            result.registry_changed = True
            result.written.append('module_registry.gni')
        if write(self.discovery / 'source_inventory.json', dump_json(source_inventory)):
            result.written.append('source_inventory.json')
        if write(self.discovery / 'repository_inventory.json', dump_json(repository_inventory)):
            result.written.append('repository_inventory.json')
        files_blob = gzip.compress(json.dumps(all_files, sort_keys=True, separators=(',', ':')).encode(), mtime=0)
        write(self.discovery / 'source_files.json.gz', files_blob)
        write(self.discovery / 'scan_cache.json', dump_json(cache))
        return result

    def render_registry(self, modules):
        lines = ['openwave_discovered_modules = [']
        for label in sorted(modules):
            lines.append('  "%s",' % label)
        lines.append(']')
        lines.append('')
        return '\n'.join(lines).encode()

    def report_changes(self, result, previous, source_inventory, repository_inventory,
                       modules, all_files, repositories):
        old_source = previous.get('source_inventory.json')
        old_repos = previous.get('repository_inventory.json')
        old_labels = {}
        if old_source:
            old_labels = self.previous_modules(old_source)
        if old_source is None:
            result.log.append('first scan: %d modules in %d build files' % (len(modules), len(source_inventory['build_files'])))
        else:
            added = sorted(set(modules) - set(old_labels))
            removed = sorted(set(old_labels) - set(modules))
            moved = []
            removed_by_name = {}
            for label in removed:
                removed_by_name.setdefault(old_labels[label]['name'], []).append(label)
            for label in list(added):
                name = modules[label]['name']
                if removed_by_name.get(name):
                    origin = removed_by_name[name].pop(0)
                    moved.append((origin, label))
                    added.remove(label)
                    removed.remove(origin)
            for label in added:
                result.messages.append('Discovered new module: %s' % (modules[label]['path'] or label))
                result.log.append('module added %s' % label)
            for label in removed:
                result.messages.append('Module removed: %s' % label)
                result.log.append('module removed %s' % label)
            for origin, label in moved:
                result.messages.append('Module relocated: %s -> %s' % (origin, label))
                result.log.append('module moved %s -> %s' % (origin, label))
            if added or removed or moved:
                result.structural_change = True
        if old_repos:
            before = old_repos.get('repositories', {})
            after = repository_inventory['repositories']
            for rel in sorted(set(after) - set(before)):
                result.log.append('repository added %s' % rel)
                result.structural_change = True
            for rel in sorted(set(before) - set(after)):
                result.log.append('repository removed %s' % rel)
                result.structural_change = True
            for rel in sorted(set(before) & set(after)):
                if before[rel].get('head') != after[rel]['head'] or before[rel].get('branch') != after[rel]['branch']:
                    result.log.append('repository revision changed %s: %s %s -> %s %s' % (
                        rel, before[rel].get('head', '')[:12], before[rel].get('branch', ''),
                        after[rel]['head'][:12], after[rel]['branch']))
                    result.structural_change = True
        self.report_files(result, previous.get('files', {}), all_files, modules)

    def previous_modules(self, old_source):
        names = old_source.get('modules')
        return names if isinstance(names, dict) else {}

    def report_files(self, result, old_files, new_files, modules):
        module_dirs = {info['path']: label for label, info in modules.items()}
        texts = {}

        def module_for(rel):
            directory = os.path.dirname(rel)
            while True:
                if directory in module_dirs:
                    return directory
                if not directory:
                    return None
                directory = os.path.dirname(directory)

        def build_text(directory):
            if directory not in texts:
                path = self.root / directory / 'BUILD.gn'
                try:
                    texts[directory] = path.read_text(errors='replace')
                except OSError:
                    texts[directory] = ''
            return texts[directory]

        for owner in sorted(set(old_files) | set(new_files)):
            old = set(old_files.get(owner, []))
            new = set(new_files.get(owner, []))
            if not old and owner not in old_files:
                continue
            added = sorted(new - old)
            removed = sorted(old - new)
            if added or removed:
                result.structural_change = True
            for rel in removed:
                result.log.append('source removed %s' % rel)
                directory = module_for(rel)
                if directory is not None and rel.endswith(self.extensions):
                    base = os.path.relpath(rel, directory)
                    if '"%s"' % base in build_text(directory):
                        result.errors.append('Source %s was removed but %s/BUILD.gn still lists it' % (rel, directory))
            for rel in added:
                result.log.append('source added %s' % rel)
                directory = module_for(rel)
                if directory is not None and rel.endswith(self.extensions) and not self.is_build_file(rel):
                    base = os.path.relpath(rel, directory)
                    if '"%s"' % base not in build_text(directory):
                        result.warnings.append('New file %s is not declared by %s/BUILD.gn' % (rel, directory))
