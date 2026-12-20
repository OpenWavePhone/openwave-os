import hashlib
import io
import json
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path

TOOL = Path(__file__).resolve().parents[1] / 'tools' / 'prebuilt_tools.py'
MANIFEST = Path(__file__).resolve().parents[1] / 'prebuilts' / 'manifest.json'
HOST_ARCH = {'x86_64': 'x86_64', 'aarch64': 'aarch64', 'arm64': 'aarch64'}.get(platform.machine().lower(), '')
COMPILER = shutil.which('cc') or shutil.which('gcc') or shutil.which('clang')

FAKE_SOURCE = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static const char *base(const char *path) { const char *slash = strrchr(path, '/'); return slash ? slash + 1 : path; }
int main(int argc, char **argv) {
    const char *name = base(argv[0]);
    const char *version = getenv("FAKE_VERSION") ? getenv("FAKE_VERSION") : "21.1.8";
    for (int index = 1; index < argc; index++) {
        if (!strcmp(argv[index], "--version") && !strcmp(name, "ld.lld")) { printf("FakeLLD %s\n", version); return 0; }
        if (!strcmp(argv[index], "--version")) { printf("fake clang version %s\n", version); return 0; }
        if (!strcmp(argv[index], "-print-resource-dir")) { puts(getenv("FAKE_RESOURCE") ? getenv("FAKE_RESOURCE") : RESOURCE); return 0; }
        if (!strcmp(argv[index], "-print-effective-triple")) { puts(getenv("FAKE_TRIPLE") ? getenv("FAKE_TRIPLE") : "x86_64-pc-linux-gnu"); return 0; }
        if (!strcmp(argv[index], "--print-targets")) {
            puts("  Registered Targets:");
            if (!getenv("FAKE_NO_AARCH64")) puts("    aarch64    - AArch64 (little endian)");
            puts("    x86-64     - 64-bit X86: EM64T and AMD64");
            return 0;
        }
    }
    return 0;
}
'''


def run(*command, **options):
    return subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


class PrebuiltCase(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.root = self.base / 'prebuilt'
        self.cache = self.base / 'cache'
        self.manifest_path = self.base / 'manifest.json'

    def archive(self, name, members):
        path = self.base / name
        with tarfile.open(path, 'w:gz') as bundle:
            for member, content in members.items():
                if isinstance(content, tarfile.TarInfo):
                    bundle.addfile(content)
                    continue
                info = tarfile.TarInfo(member)
                info.size = len(content)
                info.mode = 0o755
                bundle.addfile(info, io.BytesIO(content))
        return path

    def write_manifest(self, archive, version='21.1.8', arch=None, extra=None, required=('clang',)):
        artifact = {'host_os': 'linux', 'host_arch': arch or HOST_ARCH or 'x86_64', 'targets': ['x86_64', 'aarch64'],
                    'url': archive.as_uri(), 'sha256': digest(archive), 'format': 'tar.gz'}
        artifact.update(extra or {})
        manifest = {'schema': 1, 'toolchains': {'kernel-llvm': {
            'version': version, 'install_dir': 'out/prebuilt/kernel-llvm/{version}/{host}',
            'required_binaries': list(required), 'optional_binaries': [], 'artifacts': [artifact]}}}
        self.manifest_path.write_text(json.dumps(manifest))
        return manifest

    def install(self, *extra, host_arch=None):
        return run(sys.executable, TOOL, 'install', f'--manifest={self.manifest_path}', '--id=kernel-llvm',
                   f'--prebuilt-root={self.root}', f'--cache={self.cache}', f'--host-os=linux',
                   f'--host-arch={host_arch or HOST_ARCH or "x86_64"}', *extra)

    def installed_dir(self):
        return self.root / 'kernel-llvm' / '21.1.8' / f'linux-{HOST_ARCH or "x86_64"}'


class ManifestTests(PrebuiltCase):
    def test_repository_manifest_pins_both_toolchains_with_valid_digests(self):
        manifest = json.loads(MANIFEST.read_text())
        self.assertEqual(sorted(manifest['toolchains']), ['kernel-llvm', 'openwave-llvm'])
        for name, toolchain in manifest['toolchains'].items():
            for artifact in toolchain['artifacts']:
                self.assertRegex(artifact['sha256'], r'^[0-9a-f]{64}$')
                self.assertTrue(artifact['url'].startswith('https://'), artifact['url'])
        kernel = manifest['toolchains']['kernel-llvm']
        self.assertEqual({item['host_arch'] for item in kernel['artifacts']}, {'x86_64', 'aarch64'})
        self.assertNotEqual(kernel['version'], manifest['toolchains']['openwave-llvm']['version'])

    def test_a_malformed_digest_is_rejected(self):
        archive = self.archive('a.tar.gz', {'t/bin/clang': b'x'})
        manifest = self.write_manifest(archive)
        manifest['toolchains']['kernel-llvm']['artifacts'][0]['sha256'] = 'abc'
        self.manifest_path.write_text(json.dumps(manifest))
        result = self.install()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('invalid sha256', result.stderr)

    def test_a_missing_host_names_what_the_manifest_provides(self):
        archive = self.archive('a.tar.gz', {'t/bin/clang': b'x'})
        self.write_manifest(archive, arch='x86_64')
        result = self.install(host_arch='aarch64')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('no pinned prebuilt for host linux-aarch64', result.stderr)
        self.assertIn('linux-x86_64', result.stderr)

    def test_an_unknown_toolchain_is_rejected(self):
        archive = self.archive('a.tar.gz', {'t/bin/clang': b'x'})
        self.write_manifest(archive)
        result = run(sys.executable, TOOL, 'install', f'--manifest={self.manifest_path}', '--id=nope',
                     f'--prebuilt-root={self.root}', f'--cache={self.cache}')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('unknown prebuilt toolchain nope', result.stderr)

    def test_an_unsupported_target_is_rejected(self):
        archive = self.archive('a.tar.gz', {'t/bin/clang': b'x'})
        self.write_manifest(archive)
        result = self.install('--target=riscv64')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('cannot target riscv64', result.stderr)

    def test_the_path_command_is_deterministic_and_architecture_specific(self):
        archive = self.archive('a.tar.gz', {'t/bin/clang': b'x'})
        self.write_manifest(archive)
        paths = []
        for arch in ('x86_64', 'aarch64'):
            result = run(sys.executable, TOOL, 'path', f'--manifest={self.manifest_path}', '--id=kernel-llvm',
                         f'--prebuilt-root={self.root}', '--host-os=linux', f'--host-arch={arch}')
            self.assertEqual(result.returncode, 0, result.stderr)
            paths.append(result.stdout.strip())
        self.assertEqual(paths[0], str(self.root / 'kernel-llvm/21.1.8/linux-x86_64'))
        self.assertEqual(paths[1], str(self.root / 'kernel-llvm/21.1.8/linux-aarch64'))


class InstallTests(PrebuiltCase):
    def test_install_extracts_atomically_records_digests_and_reuses_the_cache(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary', 'top/lib/x': b'lib'})
        self.write_manifest(archive)
        result = self.install()
        self.assertEqual(result.returncode, 0, result.stderr)
        target = self.installed_dir()
        self.assertEqual((target / 'bin/clang').read_bytes(), b'binary')
        self.assertEqual((target / '.archive-sha256').read_text().strip(), digest(archive))
        record = json.loads((target / '.prebuilt.json').read_text())
        self.assertEqual(record['binaries']['clang'], hashlib.sha256(b'binary').hexdigest())
        self.assertEqual(sorted(entry.name for entry in target.parent.iterdir()), [target.name])
        archive.unlink()
        again = self.install('--offline')
        self.assertEqual(again.returncode, 0, again.stderr)
        self.assertIn('present', again.stdout)

    def test_a_checksum_mismatch_leaves_nothing_behind(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        manifest = self.write_manifest(archive)
        manifest['toolchains']['kernel-llvm']['artifacts'][0]['sha256'] = '0' * 64
        self.manifest_path.write_text(json.dumps(manifest))
        result = self.install()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('SHA-256 mismatch', result.stderr)
        self.assertFalse(self.installed_dir().exists())
        self.assertEqual([item.name for item in self.cache.iterdir()] if self.cache.exists() else [], [])

    def test_a_missing_archive_without_network_gives_a_clear_error(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        manifest = self.write_manifest(archive)
        manifest['toolchains']['kernel-llvm']['artifacts'][0]['url'] = (self.base / 'missing.tar.gz').as_uri()
        self.manifest_path.write_text(json.dumps(manifest))
        result = self.install()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('cannot download', result.stderr)

    def test_offline_mode_never_downloads(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        self.write_manifest(archive)
        result = self.install('--offline')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('offline mode is set', result.stderr)
        self.assertFalse(self.cache.exists())

    def test_the_environment_switch_also_forces_offline(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        self.write_manifest(archive)
        result = run(sys.executable, TOOL, 'install', f'--manifest={self.manifest_path}', '--id=kernel-llvm',
                     f'--prebuilt-root={self.root}', f'--cache={self.cache}', '--host-os=linux',
                     f'--host-arch={HOST_ARCH or "x86_64"}', env=dict(os.environ, OPENWAVE_PREBUILT_OFFLINE='1'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('offline mode is set', result.stderr)

    def test_unsafe_archive_members_are_refused(self):
        for bad in ('../escape', '/absolute'):
            with self.subTest(member=bad):
                archive = self.archive('bad.tar.gz', {'top/bin/clang': b'x', bad: b'evil'})
                self.write_manifest(archive)
                result = self.install()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('unsafe archive member', result.stderr)
                self.assertFalse(self.installed_dir().exists())
                self.assertFalse((self.base / 'escape').exists())

    def test_a_symlink_that_leaves_the_tree_is_refused(self):
        link = tarfile.TarInfo('top/bin/link')
        link.type = tarfile.SYMTYPE
        link.linkname = '../../../../etc/passwd'
        archive = self.archive('link.tar.gz', {'top/bin/clang': b'x', 'top/bin/link': link})
        self.write_manifest(archive)
        result = self.install()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.installed_dir().exists())

    def test_two_top_level_directories_are_refused(self):
        archive = self.archive('two.tar.gz', {'one/bin/clang': b'x', 'two/bin/clang': b'y'})
        self.write_manifest(archive)
        result = self.install()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('expected one top-level directory', result.stderr)

    def test_an_unpinned_existing_directory_is_never_overwritten(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        self.write_manifest(archive)
        self.installed_dir().mkdir(parents=True)
        (self.installed_dir() / 'keep').write_text('mine')
        result = self.install()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('is not the pinned kernel-llvm', result.stderr)
        self.assertEqual((self.installed_dir() / 'keep').read_text(), 'mine')

    def test_an_unexpected_install_directory_is_refused(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        self.write_manifest(archive)
        result = self.install(f'--expect-dir={self.base / "elsewhere"}')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('the build expects', result.stderr)
        self.assertFalse(self.installed_dir().exists())

    def test_a_different_requested_version_is_refused_without_upgrading(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'binary'})
        self.write_manifest(archive)
        result = self.install('--version=22.1.8')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('pinned to 21.1.8', result.stderr)


@unittest.skipUnless(HOST_ARCH and COMPILER, 'needs a C compiler on an x86_64 or aarch64 host')
class VerifyTests(PrebuiltCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.fake = Path(cls.build.name) / 'fake'
        source = Path(cls.build.name) / 'fake.c'
        source.write_text(FAKE_SOURCE)
        result = run(COMPILER, '-DRESOURCE="/placeholder"', source, '-o', cls.fake)
        if result.returncode:
            raise unittest.SkipTest(result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def toolchain(self, skip=(), version='21.1.8'):
        tools = ['clang', 'clang++', 'ld.lld', 'llvm-ar', 'llvm-nm', 'llvm-objcopy', 'llvm-objdump',
                 'llvm-readelf', 'llvm-strip']
        stage = self.base / 'stage' / 'llvm'
        (stage / 'bin').mkdir(parents=True)
        for name in tools:
            if name not in skip:
                shutil.copy(self.fake, stage / 'bin' / name)
        (stage / 'lib' / 'clang' / '21').mkdir(parents=True)
        return stage

    def pack(self, stage, **options):
        archive = self.base / 'toolchain.tar.gz'
        with tarfile.open(archive, 'w:gz') as bundle:
            bundle.add(stage, arcname='llvm-21.1.8-fake')
        self.write_manifest(archive, required=('clang', 'clang++', 'ld.lld', 'llvm-ar', 'llvm-nm', 'llvm-objcopy',
                                               'llvm-objdump', 'llvm-readelf', 'llvm-strip'), **options)
        result = self.install()
        self.assertEqual(result.returncode, 0, result.stderr)

    def verify(self, *extra, env=None):
        return run(sys.executable, TOOL, 'verify-kernel', f'--manifest={self.manifest_path}', '--id=kernel-llvm',
                   f'--prebuilt-root={self.root}', '--host-os=linux', f'--host-arch={HOST_ARCH}',
                   f'--stamp={self.base / "stamp"}', f'--depfile={self.base / "stamp.d"}', *extra,
                   env=dict(os.environ, **(env or {})))

    def resource_env(self):
        return {'FAKE_RESOURCE': str(self.installed_dir() / 'lib' / 'clang' / '21')}

    def test_a_complete_toolchain_verifies_and_the_stamp_is_stable(self):
        self.pack(self.toolchain())
        result = self.verify(env=self.resource_env())
        self.assertEqual(result.returncode, 0, result.stderr)
        stamp = self.base / 'stamp'
        self.assertIn('kernel-llvm 21.1.8', stamp.read_text())
        self.assertIn('fake clang version 21.1.8', stamp.read_text())
        before = stamp.stat().st_mtime_ns
        self.assertEqual(self.verify(env=self.resource_env()).returncode, 0)
        self.assertEqual(before, stamp.stat().st_mtime_ns)
        self.assertIn('clang', (self.base / 'stamp.d').read_text())

    def test_missing_required_tools_fail_and_leave_no_stamp(self):
        self.pack(self.toolchain(skip=('ld.lld', 'llvm-nm')))
        result = self.verify(env=self.resource_env())
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('ld.lld, llvm-nm', result.stderr)
        self.assertFalse((self.base / 'stamp').exists())

    def test_the_host_compiler_is_never_a_substitute(self):
        self.pack(self.toolchain(skip=('clang',)))
        result = self.verify(env=dict(self.resource_env(), PATH=f'/usr/bin:/bin:{os.environ["PATH"]}'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('required tools missing', result.stderr)
        self.assertFalse((self.base / 'stamp').exists())

    def test_a_wrong_compiler_version_is_rejected(self):
        self.pack(self.toolchain())
        env = dict(self.resource_env(), FAKE_VERSION='20.1.0')
        result = self.verify(env=env)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('expected version 21.1.8', result.stderr)

    def test_a_missing_target_backend_is_rejected(self):
        self.pack(self.toolchain())
        result = self.verify(env=dict(self.resource_env(), FAKE_NO_AARCH64='1'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('without the aarch64 backend', result.stderr)

    def test_a_resource_directory_outside_the_toolchain_is_rejected(self):
        self.pack(self.toolchain())
        result = self.verify(env={'FAKE_RESOURCE': '/usr/lib/llvm-21/lib/clang/21'})
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('resource directory', result.stderr)

    def test_the_openwave_default_triple_is_rejected(self):
        self.pack(self.toolchain())
        result = self.verify(env=dict(self.resource_env(), FAKE_TRIPLE='x86_64-unknown-openwave'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('OpenWave triple', result.stderr)

    def test_a_modified_binary_is_detected(self):
        self.pack(self.toolchain())
        with open(self.installed_dir() / 'bin' / 'llvm-nm', 'ab') as stream:
            stream.write(b'\0')
        result = self.verify(env=self.resource_env())
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('does not match the digest recorded at installation', result.stderr)

    def test_a_script_is_not_a_host_executable(self):
        self.pack(self.toolchain())
        clang = self.installed_dir() / 'bin' / 'clang'
        clang.unlink()
        clang.write_text('#!/bin/sh\necho clang version 21.1.8\n')
        clang.chmod(0o755)
        record = json.loads((self.installed_dir() / '.prebuilt.json').read_text())
        record['binaries']['clang'] = digest(clang)
        (self.installed_dir() / '.prebuilt.json').write_text(json.dumps(record))
        result = self.verify(env=self.resource_env())
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('is not a', result.stderr)

    def test_a_path_inside_the_userspace_toolchain_is_forbidden(self):
        self.pack(self.toolchain())
        result = self.verify(f'--forbid={self.root / "kernel-llvm"}', env=self.resource_env())
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('overlaps the userspace toolchain path', result.stderr)

    def test_a_missing_installation_is_reported(self):
        archive = self.archive('a.tar.gz', {'top/bin/clang': b'x'})
        self.write_manifest(archive)
        result = self.verify()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('is not installed', result.stderr)


if __name__ == '__main__':
    unittest.main()
