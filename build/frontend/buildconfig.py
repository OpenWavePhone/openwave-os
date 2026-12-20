import hashlib
import json
import os
import re
import shutil
import subprocess
from pathlib import Path

from .ninja_build import load_pin
from .scanner import dump_json, read_json, write_if_changed, ScanError

STATE_SCHEMA = 1


def file_digest(path):
    try:
        return hashlib.sha256(Path(path).read_bytes()).hexdigest()
    except OSError:
        return ''


def supports_frontend(binary):
    try:
        result = subprocess.run([str(binary), '--help'], capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return False
    return 'frontend_file' in (result.stdout + result.stderr)


def ninja_log_limit(binary):
    try:
        result = subprocess.run([str(binary), '--version'], capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return None
    pin = load_pin()
    return pin['build_log_version'] if result.stdout.strip() == pin['version'] else None


def build_log_version(build_dir):
    try:
        with open(Path(build_dir) / '.ninja_log', 'rb') as stream:
            match = re.match(rb'# ninja log v(\d+)', stream.readline(64))
    except OSError:
        return None
    return int(match.group(1)) if match else None


def find_gn(root, explicit=None):
    candidates = []
    if explicit:
        candidates.append(Path(explicit))
    if os.environ.get('OPENWAVE_GN'):
        candidates.append(Path(os.environ['OPENWAVE_GN']))
    candidates.append(Path(root) / 'out' / 'gn' / 'gn')
    found = shutil.which('gn')
    if found:
        candidates.append(Path(found))
    candidates.append(Path.home() / 'Projects' / 'gn' / 'out' / 'gn')
    for candidate in candidates:
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return candidate
    return None


def find_ninja(root, explicit=None):
    chosen = explicit or os.environ.get('OPENWAVE_NINJA')
    candidate = Path(chosen) if chosen else Path(root) / load_pin()['install_dir'] / 'bin' / 'ninja'
    if candidate.is_file() and os.access(candidate, os.X_OK) and supports_frontend(candidate):
        return candidate
    return None


class BuildState:
    def __init__(self, discovery_dir, build_dir):
        self.path = Path(discovery_dir) / 'discovery_state.json'
        self.key = str(build_dir)
        self.corrupted = False
        try:
            data = read_json(self.path)
        except ScanError:
            data = None
            self.corrupted = True
        if not isinstance(data, dict) or data.get('schema') != STATE_SCHEMA or not isinstance(data.get('builds'), dict):
            if data is not None:
                self.corrupted = True
            data = {'schema': STATE_SCHEMA, 'builds': {}}
        self.data = data

    @property
    def record(self):
        value = self.data['builds'].get(self.key)
        return value if isinstance(value, dict) else None

    def save(self, record):
        self.data['builds'][self.key] = record
        write_if_changed(self.path, dump_json(self.data))


def current_record(build_dir, scan):
    return {
        'args_digest': file_digest(Path(build_dir) / 'args.gn'),
        'registry_digest': scan.registry_digest,
        'build_files_digest': scan.build_files_digest,
        'manifests_digest': scan.manifests_digest,
        'revisions': {rel: scan.revisions[rel] for rel in sorted(set(scan.build_file_repos.values()))
                      if rel in scan.revisions},
    }


def regeneration_reasons(build_dir, scan, state, force):
    build_dir = Path(build_dir)
    reasons = []
    if force:
        reasons.append('--force-gn requested')
    if not (build_dir / 'build.ninja').is_file():
        reasons.append('build directory has not been generated')
    record = state.record
    current = current_record(build_dir, scan)
    if record is None:
        if (build_dir / 'build.ninja').is_file():
            reasons.append('no previous generation record')
        return reasons
    if record.get('args_digest') != current['args_digest']:
        reasons.append('build arguments changed')
    if scan.registry_changed or record.get('registry_digest') != current['registry_digest']:
        reasons.append('module registry changed')
    if record.get('build_files_digest') != current['build_files_digest']:
        reasons.append('BUILD.gn or .gni files changed')
    if record.get('manifests_digest') != current['manifests_digest']:
        reasons.append('repository manifests changed')
    old_revisions = record.get('revisions', {})
    for rel, value in current['revisions'].items():
        if rel in old_revisions and old_revisions[rel] != value:
            reasons.append('repository %s changed revision or branch' % rel)
    return reasons
