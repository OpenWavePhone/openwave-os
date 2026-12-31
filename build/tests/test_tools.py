import hashlib
import os
import subprocess
import sys
import tarfile
import tempfile
import types
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
EXTERNAL = TOOLS / 'external_build.py'
SOURCE = TOOLS / 'source_tools.py'
TOOLCHAIN = TOOLS / 'toolchain_tools.py'
STAGE = TOOLS / 'stage_tools.py'
ROOTFS = TOOLS / 'rootfs_tools.py'
IMAGE = TOOLS / 'image_tools.py'


def run(command, **options):
    return subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)


class ExternalBuildTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.sysroot = self.base / 'sysroot'
        self.manifests = self.base / 'manifests'
        self.stamps = self.base / 'stamps'

    def package(self, name, files, contents=None):
        root = self.base / 'src' / name
        root.mkdir(parents=True, exist_ok=True)
        lines = ['all:\n\t@true\n', 'install:\n']
        for target, source in files.items():
            lines.append(f'\tinstall -D -m 0644 {source} $(DESTDIR)/usr/{target}\n')
            (root / source).write_text((contents or {}).get(source, source))
        (root / 'Makefile').write_text(''.join(lines))
        return root

    def build(self, name, root, *extra):
        return run([sys.executable, EXTERNAL, '--kind=make', f'--name={name}', f'--source={root}',
                    f'--work={self.base / "work" / name}', f'--install-root={self.sysroot}',
                    f'--stamp={self.stamps / name}.stamp', f'--manifest={self.manifests / name}.json',
                    f'--manifest-dir={self.manifests}', f'--depfile={self.base / name}.d',
                    '--jobs=1', *extra])

    def test_install_creates_manifest_and_sysroot_files(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        result = self.build('alpha', root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/lib/a.txt').read_text(), 'a.txt')
        manifest = (self.manifests / 'alpha.json').read_text()
        self.assertIn('usr/lib/a.txt', manifest)
        self.assertIn(hashlib.sha256(b'a.txt').hexdigest(), manifest)

    def test_seed_files_are_copied_into_the_source_copy_and_updated(self):
        root = self.package('seeded', {})
        (root / 'Makefile').write_text('all:\n\tcp .config built.txt\ninstall:\n\tinstall -D -m 0644 built.txt $(DESTDIR)/usr/share/built.txt\n')
        seed = self.base / 'seed.config'
        seed.write_text('one')
        result = self.build('seeded', root, f'--seed={seed}=.config')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/share/built.txt').read_text(), 'one')
        seed.write_text('two')
        result = self.build('seeded', root, f'--seed={seed}=.config')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/share/built.txt').read_text(), 'two')

    def test_install_files_replace_make_install_and_remove_drops_files(self):
        root = self.package('manual', {})
        (root / 'Makefile').write_text('all:\n\tprintf lib > libx.a\ninstall:\n\texit 1\n')
        extra = self.base / 'extra.pc'
        extra.write_text('pc')
        result = self.build('manual', root, '--skip-install', '--install-file=libx.a=usr/lib64/libx5.a',
                            f'--install-file={extra}=usr/lib64/pkgconfig/x.pc',
                            '--install-file=libx.a=usr/bin/unwanted', '--remove=usr/bin/unwanted')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/lib64/libx5.a').read_text(), 'lib')
        self.assertEqual((self.sysroot / 'usr/lib64/pkgconfig/x.pc').read_text(), 'pc')
        self.assertFalse((self.sysroot / 'usr/bin/unwanted').exists())

    def test_unchanged_rebuild_keeps_outputs_untouched(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        self.assertEqual(self.build('alpha', root).returncode, 0)
        manifest = self.manifests / 'alpha.json'
        stamp = self.stamps / 'alpha.stamp'
        before = (manifest.stat().st_mtime_ns, stamp.stat().st_mtime_ns)
        result = self.build('alpha', root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('unchanged', result.stdout)
        self.assertEqual(before, (manifest.stat().st_mtime_ns, stamp.stat().st_mtime_ns))

    def test_two_packages_cannot_own_the_same_file(self):
        first = self.package('alpha', {'lib/shared.txt': 'a.txt'}, {'a.txt': 'one'})
        second = self.package('beta', {'lib/shared.txt': 'b.txt'}, {'b.txt': 'two'})
        self.assertEqual(self.build('alpha', first).returncode, 0)
        result = self.build('beta', second)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('usr/lib/shared.txt (owned by alpha)', result.stderr)
        self.assertEqual((self.sysroot / 'usr/lib/shared.txt').read_text(), 'one')
        self.assertEqual(self.build('beta', second, '--allow-overwrite').returncode, 0)
        self.assertEqual((self.sysroot / 'usr/lib/shared.txt').read_text(), 'two')

    def test_private_roots_do_not_conflict_with_other_packages(self):
        first = self.package('alpha', {'lib/a.txt': 'a.txt'}, {'a.txt': 'one'})
        second = self.package('beta', {'lib/a.txt': 'a.txt'}, {'a.txt': 'two'})
        self.assertEqual(self.build('alpha', first, '--private-root').returncode, 0)
        result = self.build('beta', second, '--private-root')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_identical_content_from_two_packages_is_allowed(self):
        first = self.package('alpha', {'lib/same.txt': 'a.txt'}, {'a.txt': 'same'})
        second = self.package('beta', {'lib/same.txt': 'b.txt'}, {'b.txt': 'same'})
        self.assertEqual(self.build('alpha', first).returncode, 0)
        self.assertEqual(self.build('beta', second).returncode, 0)

    def test_files_dropped_from_a_package_are_removed_from_the_sysroot(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt', 'lib/b.txt': 'b.txt'})
        self.assertEqual(self.build('alpha', root).returncode, 0)
        self.assertTrue((self.sysroot / 'usr/lib/b.txt').exists())
        (root / 'Makefile').write_text(
            'all:\n\t@true\ninstall:\n\tinstall -D -m 0644 a.txt $(DESTDIR)/usr/lib/a.txt\n')
        self.assertEqual(self.build('alpha', root).returncode, 0)
        self.assertFalse((self.sysroot / 'usr/lib/b.txt').exists())
        self.assertTrue((self.sysroot / 'usr/lib/a.txt').exists())

    def test_source_directory_is_not_modified(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        before = sorted(path.name for path in root.rglob('*'))
        self.assertEqual(self.build('alpha', root).returncode, 0)
        self.assertEqual(before, sorted(path.name for path in root.rglob('*')))

    def test_path_placeholder_expands_to_the_inherited_path(self):
        root = self.base / 'src' / 'pathcheck'
        root.mkdir(parents=True)
        (root / 'Makefile').write_text(
            'all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)/usr\n\techo "$$PATH" > $(DESTDIR)/usr/path.txt\n')
        result = self.build('pathcheck', root, '--env=PATH=/first:@PATH@')
        self.assertEqual(result.returncode, 0, result.stderr)
        value = (self.sysroot / 'usr/path.txt').read_text().strip()
        self.assertTrue(value.startswith('/first:'))
        self.assertIn(os.environ['PATH'], value)

    def test_depfile_walks_the_source_when_only_absolute_extra_roots_are_given(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        extra = self.base / 'extra'
        extra.mkdir()
        (extra / 'shared.cmake').write_text('x')
        self.assertEqual(self.build('alpha', root, f'--depfile-root={extra}').returncode, 0)
        depfile = (self.base / 'alpha.d').read_text()
        self.assertIn(str(root / 'Makefile'), depfile)
        self.assertIn(str(extra / 'shared.cmake'), depfile)

    def test_depfile_ignores_meson_lock_files(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        (root / 'subprojects').mkdir()
        (root / 'subprojects' / '.wraplock').write_text('')
        (root / 'subprojects' / 'real.wrap').write_text('x')
        self.assertEqual(self.build('alpha', root).returncode, 0)
        depfile = (self.base / 'alpha.d').read_text()
        self.assertNotIn('.wraplock', depfile)
        self.assertIn(str(root / 'subprojects' / 'real.wrap'), depfile)

    def test_depfile_relative_roots_limit_the_walk_to_those_subdirectories(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        (root / 'inside').mkdir()
        (root / 'inside' / 'one.txt').write_text('1')
        (root / 'outside.txt').write_text('2')
        self.assertEqual(self.build('alpha', root, '--depfile-root=inside').returncode, 0)
        depfile = (self.base / 'alpha.d').read_text()
        self.assertIn(str(root / 'inside' / 'one.txt'), depfile)
        self.assertNotIn(str(root / 'outside.txt'), depfile)

    def test_depfile_lists_source_files(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        self.assertEqual(self.build('alpha', root).returncode, 0)
        depfile = (self.base / 'alpha.d').read_text()
        self.assertIn(str(root / 'Makefile'), depfile)
        self.assertTrue(depfile.startswith(str(self.stamps / 'alpha.stamp') + ':'))

    def test_depfile_escapes_characters_that_ninja_would_misread(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        (root / 'list#C').write_text('x')
        (root / 'with space').write_text('x')
        (root / 'cost$1').write_text('x')
        self.assertEqual(self.build('alpha', root).returncode, 0)
        depfile = (self.base / 'alpha.d').read_text()
        self.assertIn(str(root / 'list\\#C'), depfile)
        self.assertIn(str(root / 'with\\ space'), depfile)
        self.assertIn(str(root / 'cost$$1'), depfile)

    def test_relocatable_install_strips_the_prefix(self):
        root = self.base / 'src' / 'reloc'
        root.mkdir(parents=True)
        (root / 'Makefile').write_text(
            'all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)$(PREFIX)/bin\n'
            '\techo $(PREFIX) > $(DESTDIR)$(PREFIX)/bin/where\n')
        prefix = self.base / 'host-root'
        result = self.build('reloc', root, f'--prefix={prefix}', '--relocatable',
                            f'--install-arg=PREFIX={prefix}')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'bin/where').read_text().strip(), str(prefix))

    def test_dangling_symlinks_stay_out_of_the_depfile(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        os.symlink('missing-target', root / 'dangling')
        self.assertEqual(self.build('alpha', root).returncode, 0)
        depfile = (self.base / 'alpha.d').read_text()
        self.assertNotIn('dangling', depfile)
        self.assertIn(str(root / 'Makefile'), depfile)

    def test_in_place_build_uses_placeholders_and_does_not_copy_the_source(self):
        root = self.base / 'src' / 'inplace'
        root.mkdir(parents=True)
        (root / 'Makefile').write_text('inst:\n\tmkdir -p $(OUT)\n\techo $(NAME) > $(OUT)/value.txt\n')
        result = self.build('inplace', root, '--in-place', '--no-build', '--install-target=inst',
                            '--no-destdir-variable', '--install-arg=OUT=@DESTDIR@/usr/share',
                            '--install-arg=NAME=@SOURCE@')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/share/value.txt').read_text().strip(), str(root))
        self.assertFalse((self.base / 'work/inplace/src').exists())

    def test_files_are_created_only_when_missing(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        result = self.build('alpha', root, '--create-if-missing=usr/include/gnu/stubs.h=placeholder',
                            '--create-if-missing=usr/lib/a.txt=ignored')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/include/gnu/stubs.h').read_text().strip(), 'placeholder')
        self.assertEqual((self.sysroot / 'usr/lib/a.txt').read_text(), 'a.txt')

    def test_inherited_compiler_variables_do_not_leak_into_builds(self):
        root = self.base / 'src' / 'envcheck'
        root.mkdir(parents=True)
        (root / 'Makefile').write_text(
            'all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)/usr\n'
            '\tprintf "[%s][%s]" "$$CFLAGS" "$$KEPT" > $(DESTDIR)/usr/env.txt\n')
        environment = dict(os.environ, CFLAGS='-DLEAK', KEPT='no')
        result = subprocess.run(
            [sys.executable, EXTERNAL, '--kind=make', '--name=envcheck', f'--source={root}',
             f'--work={self.base / "work" / "envcheck"}', f'--install-root={self.sysroot}',
             f'--stamp={self.stamps / "envcheck.stamp"}', f'--manifest={self.manifests / "envcheck.json"}',
             f'--manifest-dir={self.manifests}', f'--depfile={self.base / "envcheck.d"}',
             '--env=KEPT=yes'], env=environment, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/env.txt').read_text(), '[][yes]')

    def test_configure_only_installs_nothing(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        result = self.build('alpha', root, '--configure-only')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('configured', result.stdout)
        self.assertFalse(self.sysroot.exists())
        self.assertFalse((self.manifests / 'alpha.json').exists())

    def test_provides_fails_when_a_listed_file_is_missing(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        result = self.build('alpha', root, '--provides=usr/lib/a.txt', '--provides=usr/lib/missing.txt')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('usr/lib/missing.txt', result.stderr)
        self.assertNotIn('usr/lib/a.txt', result.stderr)

    def test_provides_accepts_files_that_were_installed(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        result = self.build('alpha', root, '--provides=usr/lib/a.txt')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_several_install_targets_run_in_order(self):
        root = self.base / 'src' / 'multi'
        root.mkdir(parents=True)
        (root / 'Makefile').write_text(
            'all:\n\t@true\n'
            'one:\n\tmkdir -p $(DESTDIR)/usr\n\techo 1 > $(DESTDIR)/usr/one.txt\n'
            'two:\n\tcat $(DESTDIR)/usr/one.txt > $(DESTDIR)/usr/two.txt\n')
        result = self.build('multi', root, '--install-target=one', '--install-target=two')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.sysroot / 'usr/two.txt').read_text().strip(), '1')

    def test_a_named_configure_script_is_used(self):
        root = self.base / 'src' / 'scripted'
        root.mkdir(parents=True)
        (root / 'Makefile.in').write_text(
            'all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)/usr\n\tcp args.txt $(DESTDIR)/usr/args.txt\n')
        (root / 'Configure').write_text('#!/bin/sh\necho "$@" > args.txt\ncp "$(dirname "$0")/Makefile.in" Makefile\n')
        (root / 'Configure').chmod(0o755)
        result = self.build('scripted', root, '--kind=autotools', '--configure-script=Configure',
                            '--configure-arg=linux-x86_64')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('linux-x86_64', (self.sysroot / 'usr/args.txt').read_text())
        result = self.build('copied', root, '--kind=autotools', '--configure-script=Configure',
                            '--configure-arg=in-the-copy', '--copy-source', '--allow-overwrite')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual({path.name for path in root.iterdir()}, {'Configure', 'Makefile.in'})

    def test_objects_of_other_builds_are_not_copied(self):
        source = self.base / 'used-tree'
        source.mkdir()
        (source / 'a.c').write_text('int a;')
        (source / 'a.o').write_bytes(b'\x7fELF old')
        (source / 'notes.o').write_text('not an object')
        sys.path.insert(0, str(TOOLS))
        try:
            import external_build
        finally:
            sys.path.remove(str(TOOLS))
        copy = self.base / 'copy'
        external_build.sync_tree(source, copy, self.base / 'copy.json')
        self.assertEqual({path.name for path in copy.iterdir()}, {'a.c', 'notes.o'})

    def test_meson_finds_build_machine_tools(self):
        sys.path.insert(0, str(TOOLS))
        try:
            import external_build
        finally:
            sys.path.remove(str(TOOLS))
        for kind, expected in (('meson', '/host/pkgconfig'), ('cmake', None)):
            arguments = types.SimpleNamespace(kind=kind, env=['PKG_CONFIG_PATH=/host/pkgconfig'])
            result = external_build.environment(arguments, lambda text: text)
            self.assertEqual(result['PKG_CONFIG_PATH'], '/host/pkgconfig')
            self.assertEqual(result.get('PKG_CONFIG_PATH_FOR_BUILD'), expected)

    def test_computed_feature_results_are_dropped_when_reconfiguring_in_place(self):
        sys.path.insert(0, str(TOOLS))
        try:
            import external_build
        finally:
            sys.path.remove(str(TOOLS))
        cache = self.base / 'CMakeCache.txt'
        cache.write_text('//Auto\nFEATURE_auto:BOOL=OFF\n\n//Given\nFEATURE_given:BOOL=ON\n\nQT_FEATURE_auto:INTERNAL=OFF\n'
                         '\n//Type\nCMAKE_BUILD_TYPE:STRING=Release\n')
        external_build.drop_computed_features(cache, ['-DFEATURE_given=ON', '-DOTHER=1'])
        text = cache.read_text()
        self.assertIn('FEATURE_given:BOOL=ON', text)
        self.assertIn('CMAKE_BUILD_TYPE:STRING=Release', text)
        self.assertNotIn('FEATURE_auto', text)
        self.assertNotIn('//Auto', text)
        self.assertIn('//Given\nFEATURE_given', text)

    def test_a_package_does_not_see_its_own_previous_install_when_reconfigured(self):
        sys.path.insert(0, str(TOOLS))
        try:
            import external_build
        finally:
            sys.path.remove(str(TOOLS))
        (self.sysroot / 'usr/lib').mkdir(parents=True)
        (self.sysroot / 'usr/lib/own.txt').write_text('own')
        (self.sysroot / 'usr/lib/foreign.txt').write_text('foreign')
        previous = {'usr/lib/own.txt': {'type': 'file'}, 'usr/lib/foreign.txt': {'type': 'file'},
                    'usr/lib': {'type': 'dir'}}
        external_build.retract(previous, self.sysroot, {'usr/lib/foreign.txt': ('other', {})})
        self.assertFalse((self.sysroot / 'usr/lib/own.txt').exists())
        self.assertTrue((self.sysroot / 'usr/lib/foreign.txt').exists())
        self.assertTrue((self.sysroot / 'usr/lib').is_dir())

    def test_directory_modes_are_applied_when_created_and_reconciled_unless_shared(self):
        sys.path.insert(0, str(TOOLS))
        try:
            import external_build
        finally:
            sys.path.remove(str(TOOLS))
        destdir = self.base / 'dest'
        (destdir / 'var/private').mkdir(parents=True)
        (destdir / 'usr/shared').mkdir(parents=True)
        files = {'var': {'type': 'dir', 'mode': 0o755}, 'var/private': {'type': 'dir', 'mode': 0o700},
                 'usr': {'type': 'dir', 'mode': 0o755}, 'usr/shared': {'type': 'dir', 'mode': 0o755}}
        external_build.merge(destdir, self.sysroot, files, {}, {})
        self.assertEqual((self.sysroot / 'var/private').stat().st_mode & 0o7777, 0o700)
        (self.sysroot / 'var/private').chmod(0o775)
        (self.sysroot / 'usr/shared').chmod(0o775)
        external_build.reconcile_directories(files, self.sysroot, {'usr/shared': {0o750}})
        self.assertEqual((self.sysroot / 'var/private').stat().st_mode & 0o7777, 0o700)
        self.assertEqual((self.sysroot / 'usr/shared').stat().st_mode & 0o7777, 0o775)

    def test_symlinks_are_created_in_the_install_tree(self):
        root = self.package('alpha', {'lib/a.txt': 'a.txt'})
        result = self.build('alpha', root, '--symlink=usr/link=../lib/a.txt')
        self.assertEqual(result.returncode, 0, result.stderr)
        link = self.sysroot / 'usr/link'
        self.assertTrue(link.is_symlink())
        self.assertEqual(os.readlink(link), '../lib/a.txt')


class SourceToolTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        content = self.base / 'content' / 'pkg-1.0'
        content.mkdir(parents=True)
        (content / 'hello.txt').write_text('hello\n')
        self.archive = self.base / 'pkg-1.0.tar.gz'
        with tarfile.open(self.archive, 'w:gz') as bundle:
            bundle.add(content, arcname='pkg-1.0')
        self.sha = hashlib.sha256(self.archive.read_bytes()).hexdigest()

    def fetch(self, sha):
        return run([sys.executable, SOURCE, 'fetch', f'--url={self.archive.as_uri()}',
                    f'--sha256={sha}', f'--archive-dir={self.base / "cache"}',
                    f'--destination={self.base / "dest"}', f'--stamp={self.base / "fetch.stamp"}'])

    def test_fetch_verifies_and_extracts(self):
        result = self.fetch(self.sha)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.base / 'dest/hello.txt').read_text(), 'hello\n')

    def test_fetch_rejects_a_wrong_checksum(self):
        result = self.fetch('0' * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('sha256 mismatch', result.stderr)
        self.assertFalse((self.base / 'dest').exists())
        self.assertFalse((self.base / 'cache/pkg-1.0.tar.gz').exists())

    def test_fetch_is_skipped_when_already_extracted(self):
        self.assertEqual(self.fetch(self.sha).returncode, 0)
        marker = self.base / 'dest/.openwave-fetched'
        before = marker.stat().st_mtime_ns
        self.assertEqual(self.fetch(self.sha).returncode, 0)
        self.assertEqual(before, marker.stat().st_mtime_ns)

    def patch(self, source, patches):
        return run([sys.executable, SOURCE, 'patch', f'--source={source}',
                    f'--destination={self.base / "patched"}', f'--stamp={self.base / "patch.stamp"}',
                    *[f'--patch={patch}' for patch in patches]])

    def test_patch_leaves_the_source_pristine_and_is_incremental(self):
        source = self.base / 'upstream'
        source.mkdir()
        (source / 'a.txt').write_text('one\n')
        patch = self.base / 'change.patch'
        patch.write_text('--- a/a.txt\n+++ b/a.txt\n@@ -1 +1 @@\n-one\n+two\n')
        result = self.patch(source, [patch])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.base / 'patched/a.txt').read_text(), 'two\n')
        self.assertEqual((source / 'a.txt').read_text(), 'one\n')
        marker = self.base / 'patched/.openwave-patched'
        before = marker.stat().st_mtime_ns
        self.assertEqual(self.patch(source, [patch]).returncode, 0)
        self.assertEqual(before, marker.stat().st_mtime_ns)

    def test_patches_already_in_the_source_are_not_applied_twice(self):
        source = self.base / 'dirty'
        source.mkdir()
        (source / 'a.txt').write_text('one\nline\n')
        first = self.base / 'first.patch'
        first.write_text('--- a/a.txt\n+++ b/a.txt\n@@ -1,2 +1,2 @@\n-one\n+two\n line\n')
        second = self.base / 'second.patch'
        second.write_text('--- a/a.txt\n+++ b/a.txt\n@@ -1,2 +1,2 @@\n two\n-line\n+last\n')
        self.assertEqual(self.patch(source, [first, second]).returncode, 0)
        (source / 'a.txt').write_text('two\nlast\n')
        result = self.patch(source, [first, second])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.base / 'patched/a.txt').read_text(), 'two\nlast\n')
        (source / 'a.txt').write_text('two\nline\n')
        self.assertEqual(self.patch(source, [first, second]).returncode, 0)
        self.assertEqual((self.base / 'patched/a.txt').read_text(), 'two\nlast\n')

    def test_include_copies_only_the_listed_directories_and_top_level_files(self):
        source = self.base / 'tree'
        for name in ('keep', 'skip'):
            (source / name).mkdir(parents=True)
            (source / name / 'f.txt').write_text(name + '\n')
        (source / 'top.txt').write_text('top')
        patch = self.base / 'noop.patch'
        patch.write_text('--- a/keep/f.txt\n+++ b/keep/f.txt\n@@ -1 +1 @@\n-keep\n+kept\n')
        result = run([sys.executable, SOURCE, 'patch', f'--source={source}',
                      f'--destination={self.base / "patched"}', f'--stamp={self.base / "p.stamp"}',
                      f'--patch={patch}', '--include=keep'])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.base / 'patched/keep/f.txt').read_text(), 'kept\n')
        self.assertTrue((self.base / 'patched/top.txt').is_file())
        self.assertFalse((self.base / 'patched/skip').exists())

    def test_autoreconf_runs_on_the_patched_copy_only(self):
        source = self.base / 'auto'
        (source / 'sub').mkdir(parents=True)
        (source / 'sub/configure.ac').write_text('one\n')
        patch = self.base / 'auto.patch'
        patch.write_text('--- a/sub/configure.ac\n+++ b/sub/configure.ac\n@@ -1 +1 @@\n-one\n+two\n')
        tools = self.base / 'tools'
        tools.mkdir()
        fake = tools / 'autoreconf'
        fake.write_text('#!/bin/sh\n[ "$1" = -fi ] && cp "$2/configure.ac" "$2/configure"\n')
        fake.chmod(0o755)
        command = [sys.executable, SOURCE, 'patch', f'--source={source}', f'--destination={self.base / "patched"}',
                   f'--stamp={self.base / "auto.stamp"}', f'--patch={patch}', '--autoreconf=sub']
        env = dict(os.environ, PATH=f'{tools}:{os.environ["PATH"]}')
        result = subprocess.run([str(part) for part in command], env=env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.base / 'patched/sub/configure').read_text(), 'two\n')
        self.assertFalse((source / 'sub/configure').exists())
        fake.write_text('#!/bin/sh\necho broken; exit 1\n')
        patch.write_text(patch.read_text().replace('+two', '+three'))
        result = subprocess.run([str(part) for part in command], env=env, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('broken', result.stderr)

    def test_patch_failure_is_an_error(self):
        source = self.base / 'upstream'
        source.mkdir()
        (source / 'a.txt').write_text('different\n')
        patch = self.base / 'change.patch'
        patch.write_text('--- a/a.txt\n+++ b/a.txt\n@@ -1 +1 @@\n-one\n+two\n')
        result = self.patch(source, [patch])
        self.assertNotEqual(result.returncode, 0)


class ToolchainToolTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)

    def sdk(self, effective='x86_64-unknown-openwave', targets='x86-64', skip=()):
        sdk = self.base / 'sdk'
        (sdk / 'bin').mkdir(parents=True, exist_ok=True)
        for name in ('clang', 'clang++', 'ld.lld', 'llvm-ar', 'llvm-nm', 'llvm-ranlib',
                     'llvm-strip', 'llvm-objcopy', 'llvm-readelf', 'llvm-objdump'):
            if name in skip:
                continue
            (sdk / 'bin' / name).write_text('#!/bin/sh\n')
            (sdk / 'bin' / name).chmod(0o755)
        if 'clang' not in skip:
            (sdk / 'bin' / 'clang').write_text(
                '#!/bin/sh\n'
                'case "$*" in\n'
                '*--version*) echo "clang version 99.0 (fake)";;\n'
                f'*-print-effective-triple*) echo {effective};;\n'
                f'*--print-targets*) printf "  Registered Targets:\\n    {targets} - backend\\n";;\n'
                f'*-print-resource-dir*) echo {sdk}/lib/clang/99;;\n'
                'esac\n')
        return sdk

    def verify(self, sdk, triple='x86_64-unknown-openwave'):
        return run([sys.executable, TOOLCHAIN, 'verify', f'--sdk={sdk}', f'--triple={triple}',
                    f'--sysroot={sdk}/sysroot/{triple}', f'--stamp={self.base / "stamp"}',
                    f'--depfile={self.base / "stamp.d"}'])

    def test_verify_records_the_compiler_and_is_stable(self):
        sdk = self.sdk()
        result = self.verify(sdk)
        self.assertEqual(result.returncode, 0, result.stderr)
        stamp = self.base / 'stamp'
        self.assertIn('clang version 99.0', stamp.read_text())
        self.assertIn('runtimes libclang_rt.builtins.a=missing', stamp.read_text())
        before = stamp.stat().st_mtime_ns
        self.assertEqual(self.verify(sdk).returncode, 0)
        self.assertEqual(before, stamp.stat().st_mtime_ns)
        self.assertIn('clang', (self.base / 'stamp.d').read_text())

    def test_verify_rejects_a_compiler_without_the_openwave_triple(self):
        result = self.verify(self.sdk(effective='x86_64-unknown-linux-gnu'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('patch is missing', result.stderr)

    def test_verify_rejects_a_missing_backend(self):
        result = self.verify(self.sdk(effective='aarch64-unknown-openwave'), 'aarch64-unknown-openwave')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('aarch64 backend', result.stderr)

    def test_verify_lists_missing_tools(self):
        result = self.verify(self.sdk(skip=('ld.lld', 'llvm-nm')))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('ld.lld, llvm-nm', result.stderr)

    def git_checkout(self):
        repo = self.base / 'llvm-project'
        repo.mkdir()
        (repo / 'file.txt').write_text('one\n')
        for command in (['init', '-q'], ['add', '.'],
                        ['-c', 'user.name=t', '-c', 'user.email=t@example.com', 'commit', '-qm', 'x']):
            self.assertEqual(run(['git', '-C', repo, *command]).returncode, 0)
        return repo

    def patch(self, repo, patch):
        return run([sys.executable, TOOLCHAIN, 'patch', f'--source={repo}', f'--patch={patch}',
                    f'--stamp={self.base / "patch.stamp"}'])

    def test_llvm_patch_applies_once_and_detects_conflicts(self):
        repo = self.git_checkout()
        patch = self.base / 'p.patch'
        patch.write_text('--- a/file.txt\n+++ b/file.txt\n@@ -1 +1 @@\n-one\n+two\n')
        first = self.patch(repo, patch)
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertIn('applied', first.stdout)
        self.assertEqual((repo / 'file.txt').read_text(), 'two\n')
        second = self.patch(repo, patch)
        self.assertIn('already applied', second.stdout)
        (repo / 'file.txt').write_text('other\n')
        third = self.patch(repo, patch)
        self.assertNotEqual(third.returncode, 0)
        self.assertEqual((repo / 'file.txt').read_text(), 'other\n')

    def test_llvm_patch_check_only_leaves_the_tree_alone(self):
        repo = self.git_checkout()
        patch = self.base / 'p.patch'
        patch.write_text('--- a/file.txt\n+++ b/file.txt\n@@ -1 +1 @@\n-one\n+two\n')
        result = run([sys.executable, TOOLCHAIN, 'patch', f'--source={repo}', f'--patch={patch}',
                      f'--stamp={self.base / "patch.stamp"}', '--check-only'])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('is not applied', result.stderr)
        self.assertEqual((repo / 'file.txt').read_text(), 'one\n')

    def test_cross_files_use_the_chosen_sdk_and_sysroot(self):
        template = self.base / 'template.in'
        template.write_text('get_filename_component(OPENWAVE_SDK "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)\n'
                            'set(OPENWAVE_TARGET_TRIPLE "@TRIPLE@")\n'
                            'set(CMAKE_SYSROOT "${OPENWAVE_SDK}/sysroot/${OPENWAVE_TARGET_TRIPLE}")\n'
                            'set(CMAKE_SYSTEM_PROCESSOR "@PROCESSOR@")\n')
        result = run([sys.executable, TOOLCHAIN, 'cross-files', '--sdk=/opt/sdk', '--sysroot=/opt/root',
                      '--triple=x86_64-unknown-openwave', f'--template={template}',
                      f'--cmake-file={self.base / "o.cmake"}', f'--meson-file={self.base / "o.ini"}',
                      f'--stamp={self.base / "cross.stamp"}', f'--depfile={self.base / "cross.d"}'])
        self.assertEqual(result.returncode, 0, result.stderr)
        cmake = (self.base / 'o.cmake').read_text()
        self.assertIn('set(OPENWAVE_SDK "/opt/sdk")', cmake)
        self.assertIn('set(CMAKE_SYSROOT "/opt/root")', cmake)
        self.assertIn('"x86_64"', cmake)
        ini = (self.base / 'o.ini').read_text()
        self.assertIn("'--sysroot=/opt/root'", ini)
        self.assertIn("sys_root = '/opt/root'", ini)

    def fake_sysroot(self, stubs='real\n', skip=()):
        sysroot = self.base / 'sysroot'
        files = ['usr/include/stdio.h', 'usr/include/features.h', 'usr/include/linux/errno.h',
                 'usr/include/c++/v1/__config_site', 'lib64/libc.so.6', 'lib64/libm.so.6',
                 'usr/lib64/crt1.o', 'usr/lib64/crti.o', 'usr/lib64/crtn.o',
                 'usr/lib/libc++.so', 'usr/lib/libc++abi.so', 'usr/lib/libunwind.so']
        for name in files:
            if name in skip:
                continue
            (sysroot / name).parent.mkdir(parents=True, exist_ok=True)
            (sysroot / name).write_text('x')
        (sysroot / 'usr/include/gnu').mkdir(parents=True, exist_ok=True)
        (sysroot / 'usr/include/gnu/stubs.h').write_text(stubs)
        return sysroot

    def fake_compiler_sdk(self):
        sdk = self.base / 'sdk2'
        (sdk / 'bin').mkdir(parents=True)
        compiler = ('#!/bin/sh\nout=\nwhile [ $# -gt 0 ]; do if [ "$1" = -o ]; then out=$2; fi; shift; done\n'
                    ': > "$out"\n')
        for name in ('clang', 'clang++'):
            (sdk / 'bin' / name).write_text(compiler)
            (sdk / 'bin' / name).chmod(0o755)
        (sdk / 'bin' / 'llvm-readelf').write_text('#!/bin/sh\necho "[Requesting program interpreter: /lib64/ld-linux-x86-64.so.2]"\n')
        (sdk / 'bin' / 'llvm-readelf').chmod(0o755)
        return sdk

    def verify_sysroot(self, sysroot, sdk):
        return run([sys.executable, TOOLCHAIN, 'verify-sysroot', f'--sdk={sdk}', f'--sysroot={sysroot}',
                    '--triple=x86_64-unknown-openwave', f'--stamp={self.base / "sysroot.stamp"}',
                    f'--depfile={self.base / "sysroot.d"}', f'--work={self.base / "smoke"}'])

    def test_sysroot_verification_accepts_a_complete_sysroot(self):
        result = self.verify_sysroot(self.fake_sysroot(), self.fake_compiler_sdk())
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('c++ smoke test links', (self.base / 'sysroot.stamp').read_text())

    def test_sysroot_verification_rejects_the_bootstrap_stubs_placeholder(self):
        result = self.verify_sysroot(self.fake_sysroot(stubs='/* OpenWave bootstrap placeholder */\n'),
                                     self.fake_compiler_sdk())
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('placeholder', result.stderr)

    def test_sysroot_verification_lists_missing_files(self):
        result = self.verify_sysroot(self.fake_sysroot(skip=('usr/lib/libc++.so', 'lib64/libc.so.6')),
                                     self.fake_compiler_sdk())
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('libc++.so', result.stderr)
        self.assertIn('libc.so.6', result.stderr)

    def test_provides_check_lists_missing_paths_and_passes_when_present(self):
        sysroot = self.base / 'provides-sysroot'
        (sysroot / 'usr/lib').mkdir(parents=True)
        (sysroot / 'usr/lib/libz.so').write_text('x')
        stamp = self.base / 'provides.stamp'
        ok = run([sys.executable, TOOLCHAIN, 'provides', f'--sysroot={sysroot}',
                  '--provides=usr/lib/libz.so', f'--stamp={stamp}'])
        self.assertEqual(ok.returncode, 0, ok.stderr)
        self.assertTrue(stamp.is_file())
        bad = run([sys.executable, TOOLCHAIN, 'provides', f'--sysroot={sysroot}',
                   '--provides=usr/lib/libz.so', '--provides=usr/lib/libgone.so',
                   f'--stamp={self.base / "bad.stamp"}'])
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn('usr/lib/libgone.so', bad.stderr + bad.stdout)

    def test_host_tools_fail_for_missing_required_programs(self):
        stamp = self.base / 'host.stamp'
        ok = run([sys.executable, TOOLCHAIN, 'host-tools', '--required', 'sh', '--optional',
                  'definitely-not-installed', f'--stamp={stamp}'])
        self.assertEqual(ok.returncode, 0, ok.stderr)
        self.assertIn('optional definitely-not-installed missing', stamp.read_text())
        bad = run([sys.executable, TOOLCHAIN, 'host-tools', '--required', 'definitely-not-installed',
                   f'--stamp={stamp}'])
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn('definitely-not-installed', bad.stderr)


class StageToolTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.raw = self.base / 'raw'
        (self.raw / 'bin').mkdir(parents=True)
        (self.raw / 'bin/busybox').write_text('program')
        for name in ('sh', 'cat'):
            os.symlink('busybox', self.raw / 'bin' / name)
        (self.raw / 'usr/bin').mkdir(parents=True)
        os.symlink('../../bin/busybox', self.raw / 'usr/bin/ls')
        self.readelf = self.base / 'readelf'
        self.readelf.write_text('#!/bin/sh\necho "  Machine: Advanced Micro Devices X86-64"\n')
        self.readelf.chmod(0o755)

    def command(self, *extra):
        return [sys.executable, STAGE, 'busybox', f'--raw={self.raw}', f'--stage={self.base / "stage"}',
                f'--readelf={self.readelf}', f'--stamp={self.base / "stage.stamp"}', *extra]

    def test_only_the_curated_applets_are_staged(self):
        result = run(self.command('--applet=cat', '--applet=ls'))
        self.assertEqual(result.returncode, 0, result.stderr)
        stage = self.base / 'stage/bin'
        self.assertEqual(sorted(path.name for path in stage.iterdir()), ['busybox', 'cat', 'ls', 'sh'])
        self.assertEqual(os.readlink(stage / 'cat'), 'busybox')
        self.assertIn('unchanged', run(self.command('--applet=cat', '--applet=ls')).stdout)

    def test_installed_programs_can_be_started(self):
        (self.base / 'data').mkdir()
        for name in ('phoc', 'phoc.ini', 'data/a.quirks', 'data/b.txt'):
            (self.base / name).write_text(name)
        stage = self.base / 'installed'
        result = run([sys.executable, STAGE, 'install-files', f'--stage={stage}', f'--file={self.base}/phoc.ini=share/phoc.ini',
                      f'--program={self.base}/phoc=bin/phoc', f'--glob={self.base}/data=share/data=*.quirks',
                      f'--depfile={self.base}/d', f'--stamp={self.base}/s'])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual({str(path.relative_to(stage)): path.stat().st_mode & 0o777 for path in stage.rglob('*') if path.is_file()},
                         {'bin/phoc': 0o755, 'share/phoc.ini': 0o644, 'share/data/a.quirks': 0o644})

    def test_a_missing_applet_or_the_wrong_machine_is_an_error(self):
        missing = run(self.command('--applet=grep'))
        self.assertNotEqual(missing.returncode, 0)
        self.assertIn('grep', missing.stderr)
        wrong = run(self.command('--applet=cat', '--machine=AArch64'))
        self.assertNotEqual(wrong.returncode, 0)
        self.assertIn('AArch64', wrong.stderr)


class TzdataStageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.source = self.base / 'tzdata'
        self.source.mkdir()
        for name in ('africa', 'antarctica', 'asia', 'australasia', 'europe', 'northamerica', 'southamerica',
                     'etcetera', 'factory', 'backward', 'zone.tab', 'zone1970.tab', 'zonenow.tab',
                     'iso3166.tab', 'LICENSE'):
            (self.source / name).write_text(name)
        (self.source / 'version').write_text('2026e\n')
        self.zic = self.base / 'zic'
        self.zic.write_text('#!/bin/sh\nmkdir -p "$2/Europe" && echo data > "$2/Europe/Istanbul"\n')
        self.zic.chmod(0o755)

    def command(self, *extra, timezone='Europe/Istanbul'):
        return [sys.executable, STAGE, 'tzdata', f'--source={self.source}', f'--stage={self.base / "stage"}',
                f'--zic={self.zic}', '--version=2026e', f'--timezone={timezone}',
                f'--depfile={self.base / "tz.d"}', f'--stamp={self.base / "tz.stamp"}', *extra]

    def test_zoneinfo_timezone_files_and_depfile_are_staged(self):
        result = run(self.command())
        self.assertEqual(result.returncode, 0, result.stderr)
        stage = self.base / 'stage'
        self.assertTrue((stage / 'usr/share/zoneinfo/Europe/Istanbul').is_file())
        self.assertTrue((stage / 'usr/share/zoneinfo/zone.tab').is_file())
        self.assertEqual((stage / 'etc/timezone').read_text(), 'Europe/Istanbul\n')
        self.assertEqual(os.readlink(stage / 'etc/localtime'), '../usr/share/zoneinfo/Europe/Istanbul')
        self.assertIn(str(self.source / 'asia'), (self.base / 'tz.d').read_text())
        self.assertIn('unchanged', run(self.command()).stdout)

    def test_wrong_version_and_unknown_timezone_are_errors(self):
        unknown = run(self.command(timezone='Mars/Base'))
        self.assertNotEqual(unknown.returncode, 0)
        self.assertIn('Mars/Base', unknown.stderr)
        (self.source / 'version').write_text('2025a\n')
        wrong = run(self.command())
        self.assertNotEqual(wrong.returncode, 0)
        self.assertIn('2026e', wrong.stderr)


class MesonOptionsTests(unittest.TestCase):
    def test_only_auto_feature_options_are_listed_and_exclusions_are_honoured(self):
        with tempfile.TemporaryDirectory() as temp:
            module = Path(temp) / 'mod'
            module.mkdir()
            (module / 'meson.options').write_text(
                "option('alpha', type : 'feature', value : 'auto')\n"
                "option('beta', type : 'feature', value : 'enabled')\n"
                "option('tools', type : 'feature', value : 'auto')\n"
                "option('gamma', type : 'boolean', value : true)\n")
            result = run([sys.executable, TOOLS / 'meson_options.py', f'--root={temp}', '--module=mod',
                          '--exclude=tools'])
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout.split(), ['-Dmod:alpha=disabled'])
            missing = run([sys.executable, TOOLS / 'meson_options.py', f'--root={temp}', '--module=none'])
            self.assertNotEqual(missing.returncode, 0)


if __name__ == '__main__':
    unittest.main()


class UserspaceToolTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)

    def test_sdk_headers_are_linked_under_the_openwave_directory(self):
        source = self.base / 'sdk'
        (source / 'libopenwave-a').mkdir(parents=True)
        (source / 'libopenwave-b').mkdir()
        (source / 'libopenwave-a' / 'A.h').write_text('a')
        (source / 'libopenwave-b' / 'B.h').write_text('b')
        arguments = [sys.executable, STAGE, 'sdk-headers', f'--source={source}',
                     f'--destination={self.base / "out"}', f'--depfile={self.base / "d"}',
                     f'--stamp={self.base / "stamp"}']
        self.assertEqual(run(arguments).returncode, 0)
        self.assertEqual((self.base / 'out/OpenWave/A.h').read_text(), 'a')
        (source / 'libopenwave-a' / 'A.h').unlink()
        self.assertEqual(run(arguments).returncode, 0)
        self.assertFalse((self.base / 'out/OpenWave/A.h').exists(follow_symlinks=False))
        (source / 'libopenwave-a' / 'B.h').write_text('x')
        self.assertNotEqual(run(arguments).returncode, 0)

    def test_install_files_copies_listed_files_and_globs_and_rejects_duplicates(self):
        config = self.base / 'config'
        config.mkdir()
        (config / 'one.xml').write_text('1')
        (config / 'two.xml').write_text('2')
        (config / 'x.conf').write_text('x')
        arguments = [sys.executable, STAGE, 'install-files', f'--stage={self.base / "stage"}',
                     f'--file={config / "x.conf"}=etc/x.conf', f'--glob={config}=usr/share/xml=*.xml',
                     f'--depfile={self.base / "d"}', f'--stamp={self.base / "stamp"}']
        self.assertEqual(run(arguments).returncode, 0)
        self.assertEqual((self.base / 'stage/usr/share/xml/two.xml').read_text(), '2')
        self.assertEqual((self.base / 'stage/etc/x.conf').read_text(), 'x')
        duplicate = arguments + [f'--file={config / "x.conf"}=etc/x.conf']
        self.assertNotEqual(run(duplicate).returncode, 0)

    def test_install_files_compiles_the_schemas_of_all_folders(self):
        compiler = self.base / 'compiler'
        compiler.write_text('#!/bin/sh\ncd "$3" && cat *.xml > "${2#--targetdir=}/gschemas.compiled"\n')
        compiler.chmod(0o755)
        for folder, name in (('a', 'one'), ('b', 'two')):
            (self.base / folder).mkdir()
            (self.base / folder / f'{name}.gschema.xml').write_text(name)
        arguments = [sys.executable, STAGE, 'install-files', f'--stage={self.base / "stage"}', f'--compile-schemas={compiler}=share/schemas',
                     f'--schemas={self.base / "a"}', f'--schemas={self.base / "b"}',
                     f'--depfile={self.base / "d"}', f'--stamp={self.base / "stamp"}']
        self.assertEqual(run(arguments).returncode, 0)
        self.assertEqual((self.base / 'stage/share/schemas/gschemas.compiled').read_text(), 'onetwo')
        self.assertIn('two.gschema.xml', (self.base / 'd').read_text())
        (self.base / 'b/one.gschema.xml').write_text('again')
        self.assertNotEqual(run(arguments).returncode, 0)


class RootfsToolTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)

    def merge(self, *extra):
        return run([sys.executable, ROOTFS, 'merge', f'--output={self.base / "out"}',
                    f'--depfile={self.base / "d"}', f'--stamp={self.base / "stamp"}', *extra])

    def tree(self, name, files):
        root = self.base / name
        for relative, text in files.items():
            (root / relative).parent.mkdir(parents=True, exist_ok=True)
            (root / relative).write_text(text)
        return root

    def test_merge_accepts_identical_duplicates_and_rejects_conflicts(self):
        first = self.tree('a', {'usr/x': 'x', 'etc/y': 'y'})
        second = self.tree('b', {'usr/x': 'x', 'usr/z': 'z'})
        self.assertEqual(self.merge(f'--entry={first}', f'--entry={second}').returncode, 0)
        self.assertEqual((self.base / 'out/usr/z').read_text(), 'z')
        self.assertEqual((self.base / 'out/etc/y').read_text(), 'y')
        third = self.tree('c', {'usr/x': 'different'})
        self.assertNotEqual(self.merge(f'--entry={first}', f'--entry={third}').returncode, 0)

    def test_merge_takes_a_subdirectory_and_honours_excludes_and_symlinks(self):
        root = self.tree('sdk', {'sysroot/t/usr/lib64/liba.so.0': 'a', 'sysroot/t/usr/include/h.h': 'h',
                                 'sysroot/t/usr/lib64/glib-2.0/x': 'x', 'bin/tool': 't'})
        (root / 'sysroot/t/usr/lib64/liba.so').symlink_to('liba.so.0')
        result = self.merge(f'--entry={root}:sysroot/t', '--exclude=usr/include', '--exclude=usr/lib64/glib-2.0')
        self.assertEqual(result.returncode, 0, result.stderr)
        out = self.base / 'out'
        self.assertTrue((out / 'usr/lib64/liba.so.0').is_file())
        self.assertEqual(os.readlink(out / 'usr/lib64/liba.so'), 'liba.so.0')
        self.assertFalse((out / 'usr/include').exists())
        self.assertFalse((out / 'usr/lib64/glib-2.0').exists())
        self.assertFalse((out / 'bin').exists())

    def test_merge_depfile_lists_every_source_and_the_stamp_changes_with_content(self):
        root = self.tree('a', {'usr/x': 'one'})
        self.assertEqual(self.merge(f'--entry={root}').returncode, 0)
        first = (self.base / 'stamp').read_text()
        self.assertIn(str(root / 'usr/x'), (self.base / 'd').read_text())
        (root / 'usr/x').write_text('two')
        self.assertEqual(self.merge(f'--entry={root}').returncode, 0)
        self.assertNotEqual((self.base / 'stamp').read_text(), first)

    def test_harden_strips_group_and_other_write_but_keeps_the_sticky_directory(self):
        sys.path.insert(0, str(TOOLS))
        try:
            import rootfs_tools
        finally:
            sys.path.remove(str(TOOLS))
        root = self.tree('r', {'usr/lib64/x': 'x', 'tmp/keep': 'k'})
        (root / 'usr/lib64').chmod(0o775)
        (root / 'usr/lib64/x').chmod(0o666)
        (root / 'tmp').chmod(0o1777)
        (root / 'link').symlink_to('usr')
        self.assertGreaterEqual(rootfs_tools.harden(root), 2)
        self.assertEqual((root / 'usr/lib64').stat().st_mode & 0o7777, 0o755)
        self.assertEqual((root / 'usr/lib64/x').stat().st_mode & 0o7777, 0o644)
        self.assertEqual((root / 'tmp').stat().st_mode & 0o7777, 0o1777)

    def test_mesa_record_hashes_the_libraries_and_patches(self):
        sysroot = self.base / 'sysroot'
        for name in ('libEGL.so.1', 'libGLESv2.so.2', 'libgbm.so.1'):
            (sysroot / 'usr/lib64').mkdir(parents=True, exist_ok=True)
            (sysroot / 'usr/lib64' / name).write_bytes(name.encode())
        build = self.base / 'build/meson-info'
        build.mkdir(parents=True)
        import json
        (build / 'intro-buildoptions.json').write_text(json.dumps([
            {'name': 'platforms', 'value': ['wayland']}, {'name': 'gallium-drivers', 'value': ['virgl']},
            {'name': 'legacy-wayland', 'value': ['bind-wayland-display']}]))
        patches = self.base / 'patches'
        patches.mkdir()
        (patches / 'a.patch').write_text('p')
        arguments = [sys.executable, ROOTFS, 'mesa-record', f'--sysroot={sysroot}', f'--build={self.base / "build"}',
                     f'--patches={patches}', f'--output={self.base / "m.json"}', f'--depfile={self.base / "d"}']
        self.assertEqual(run(arguments).returncode, 0)
        record = json.loads((self.base / 'm.json').read_text())
        self.assertEqual(record['libraries']['usr/lib64/libEGL.so.1'], hashlib.sha256(b'libEGL.so.1').hexdigest())
        self.assertEqual(record['patches']['a.patch'], hashlib.sha256(b'p').hexdigest())
        self.assertTrue(record['bind_wayland_display'])
        (sysroot / 'usr/lib64/libgbm.so.1').unlink()
        self.assertNotEqual(run(arguments).returncode, 0)


class ImageToolTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        sys.path.insert(0, str(TOOLS))
        try:
            import image_tools
        finally:
            sys.path.remove(str(TOOLS))
        self.tools = image_tools

    def test_tree_digest_changes_with_added_files_content_links_and_modes(self):
        root = self.base / 'tree'
        (root / 'usr/libexec').mkdir(parents=True)
        (root / 'usr/libexec/helper').write_text('one')
        baseline = self.tools.tree_digest(root)
        self.assertEqual(baseline, self.tools.tree_digest(root))
        (root / 'usr/libexec/added').write_text('x')
        added = self.tools.tree_digest(root)
        self.assertNotEqual(baseline, added)
        (root / 'usr/libexec/helper').write_text('two')
        edited = self.tools.tree_digest(root)
        self.assertNotEqual(added, edited)
        os.symlink('helper', root / 'usr/libexec/link')
        linked = self.tools.tree_digest(root)
        self.assertNotEqual(edited, linked)
        os.chmod(root / 'usr/libexec/helper', 0o755)
        self.assertNotEqual(linked, self.tools.tree_digest(root))

    def test_depfile_inputs_list_regular_files_and_skip_links_and_separator_names(self):
        root = self.base / 'tree'
        (root / 'a').mkdir(parents=True)
        (root / 'a/x').write_text('x')
        (root / 'a/bad^name').write_text('y')
        (root / 'a/link').symlink_to('x')
        single = self.base / 'single'
        single.write_text('s')
        found = self.tools.depfile_inputs([root, single, self.base / 'missing'])
        self.assertEqual(sorted(path.name for path in found), ['single', 'x'])

    def test_free_space_is_reported_in_whole_gibibytes(self):
        self.assertGreaterEqual(self.tools.free_gb(self.base), 0)

    def test_file_digest_matches_sha256(self):
        path = self.base / 'f'
        path.write_bytes(b'abc' * 100000)
        self.assertEqual(self.tools.file_digest(path), hashlib.sha256(b'abc' * 100000).hexdigest())

    def test_prepare_refuses_a_rootfs_without_the_launcher(self):
        arguments = [sys.executable, IMAGE, 'prepare', f'--root={self.base}', f'--sdk={self.base}', '--triple=t',
                     f'--rootfs={self.base / "rootfs"}', f'--work={self.base / "work"}', f'--boot-build={self.base}',
                     f'--rpms={self.base}', f'--daemons-stage={self.base}', f'--systemd-stage={self.base}',
                     f'--dbus-stage={self.base}', f'--sysroot={self.base}', f'--depfile={self.base / "d"}',
                     f'--stamp={self.base / "s"}']
        (self.base / 'rootfs').mkdir()
        result = run(arguments)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('no launcher', result.stderr)
