import hashlib
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

GIT_ENV = dict(os.environ, GIT_OPTIONAL_LOCKS='0', LC_ALL='C')


class RepositoryError(Exception):
    pass


def git(path, *args, check=True):
    result = subprocess.run(['git', '-C', str(path), *args], capture_output=True, env=GIT_ENV)
    if check and result.returncode != 0:
        message = result.stderr.decode('utf-8', 'replace').strip()
        raise RepositoryError('git %s failed in %s: %s' % (' '.join(args), path, message))
    return result


def classify(path):
    marker = Path(path) / '.git'
    if marker.is_dir():
        return 'git'
    try:
        text = marker.read_text(errors='replace').strip()
    except OSError:
        return 'invalid'
    if not text.startswith('gitdir:'):
        return 'invalid'
    target = text.split(':', 1)[1].strip().replace('\\', '/')
    if '/worktrees/' in target:
        return 'worktree'
    if '/modules/' in target:
        return 'submodule'
    return 'gitfile'


def find_repo_tool_root(root):
    current = Path(root).resolve()
    for candidate in [current, *current.parents]:
        if (candidate / '.repo').is_dir():
            return candidate
    return None


def read_head(path):
    result = git(path, 'rev-parse', '--verify', '-q', 'HEAD', check=False)
    if result.returncode != 0:
        return 'unborn'
    return result.stdout.decode().strip()


def read_branch(path):
    result = git(path, 'symbolic-ref', '-q', '--short', 'HEAD', check=False)
    if result.returncode != 0:
        return 'detached'
    return result.stdout.decode().strip()


def toplevel(path):
    return git(path, 'rev-parse', '--show-toplevel').stdout.decode().strip()


def split_nul(data):
    parts = data.split(b'\0')
    if parts and parts[-1] == b'':
        parts.pop()
    return parts


def list_files(path):
    result = git(path, 'ls-files', '-z', '--cached', '--others', '--exclude-standard')
    return {name.decode('utf-8', 'surrogateescape') for name in split_nul(result.stdout)}


def porcelain(path):
    result = git(path, 'status', '--porcelain=v2', '-z', '--untracked-files=no')
    parts = split_nul(result.stdout)
    deleted = set()
    renamed = []
    modified = []
    index = 0
    while index < len(parts):
        record = parts[index].decode('utf-8', 'surrogateescape')
        index += 1
        kind = record[:1]
        if kind == '1':
            fields = record.split(' ', 8)
            state = fields[1]
            name = fields[8]
            if state[1] == 'D':
                deleted.add(name)
            else:
                modified.append(name)
        elif kind == '2':
            fields = record.split(' ', 9)
            name = fields[9]
            original = parts[index].decode('utf-8', 'surrogateescape') if index < len(parts) else ''
            index += 1
            renamed.append((original, name))
        elif kind == 'u':
            fields = record.split(' ', 10)
            modified.append(fields[10])
    return {'deleted': deleted, 'renamed': renamed, 'modified': modified, 'raw': b'\0'.join(parts)}


class Repository:
    def __init__(self, relpath, kind):
        self.relpath = relpath
        self.kind = kind
        self.head = ''
        self.branch = ''
        self.dirty = ''
        self.files = None
        self.error = None
        self.scanned = False

    def describe(self):
        return {'kind': self.kind, 'head': self.head, 'branch': self.branch,
                'dirty_digest': self.dirty, 'scanned': self.scanned}


def inspect_repository(root, repo, full):
    path = Path(root) / repo.relpath if repo.relpath != '.' else Path(root)
    try:
        repo.head = read_head(path)
        repo.branch = read_branch(path)
        if not full:
            return repo
        files = list_files(path)
        state = porcelain(path)
        files -= state['deleted']
        repo.files = files
        repo.dirty = hashlib.sha256(state['raw']).hexdigest() if state['raw'] else ''
        repo.scanned = True
    except RepositoryError as error:
        repo.error = str(error)
    return repo


def inspect_all(root, repositories, repo_only, workers):
    def work(repo):
        full = repo.kind != 'invalid' and not any(
            repo.relpath == item or repo.relpath.startswith(item + '/') for item in repo_only)
        if repo.kind == 'invalid':
            repo.error = 'invalid .git metadata in %s' % repo.relpath
            return repo
        return inspect_repository(root, repo, full)

    with ThreadPoolExecutor(max_workers=max(1, workers)) as pool:
        return list(pool.map(work, repositories))
