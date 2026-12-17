import gzip
import json
import os
import shutil
import tempfile
import unittest
from pathlib import Path

from build.frontend import buildconfig, scanner
from build.frontend.tests import fixture


class ScannerCase(unittest.TestCase):
    git = True

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name) / 'tree'
        fixture.make_project(self.root, git=self.git)
        self.out = self.root / 'out'

    def scan(self, **options):
        return scanner.Scanner(self.root, self.out, **options).scan()

    def registry(self):
        return (self.out / 'discovery' / 'module_registry.gni').read_text()


class DiscoveryTests(ScannerCase):
    def test_only_declared_modules_are_registered(self):
        result = self.scan()
        self.assertEqual(sorted(result.modules), ['//app:app'])
        self.assertNotIn('helper', self.registry())
        self.assertEqual(result.errors, [])

    def test_outputs_are_deterministic_and_untouched_when_nothing_changed(self):
        first = self.scan()
        self.assertIn('module_registry.gni', first.written)
        stamps = {p.name: p.stat().st_mtime_ns for p in (self.out / 'discovery').iterdir()}
        second = self.scan()
        self.assertEqual(second.written, [])
        self.assertFalse(second.registry_changed)
        again = {p.name: p.stat().st_mtime_ns for p in (self.out / 'discovery').iterdir()}
        for name in ('module_registry.gni', 'source_inventory.json', 'repository_inventory.json'):
            self.assertEqual(stamps[name], again[name])
        copy = Path(self.temp.name) / 'copy'
        shutil.copytree(self.root, copy)
        other = scanner.Scanner(copy, copy / 'out').scan()
        self.assertEqual(other.registry_digest, first.registry_digest)
        self.assertEqual((copy / 'out' / 'discovery' / 'module_registry.gni').read_text(), self.registry())

    def test_new_module_is_discovered_and_registry_regenerated(self):
        self.scan()
        fixture.write(self.root / 'system' / 'services' / 'example' / 'BUILD.gn',
                      'openwave_module("example") {\n}\n')
        result = self.scan()
        self.assertIn('Discovered new module: system/services/example', result.messages)
        self.assertTrue(result.registry_changed)
        self.assertIn('//system/services/example:example', self.registry())

    def test_removed_module_is_reported(self):
        fixture.write(self.root / 'extra' / 'BUILD.gn', 'openwave_module("extra") {\n}\n')
        self.scan()
        shutil.rmtree(self.root / 'extra')
        result = self.scan()
        self.assertIn('Module removed: //extra:extra', result.messages)
        self.assertNotIn('extra', self.registry())

    def test_relocated_module_is_reported_as_moved(self):
        fixture.write(self.root / 'old' / 'BUILD.gn', 'openwave_module("thing") {\n}\n')
        self.scan()
        (self.root / 'new').mkdir()
        shutil.move(str(self.root / 'old' / 'BUILD.gn'), str(self.root / 'new' / 'BUILD.gn'))
        (self.root / 'old').rmdir()
        result = self.scan()
        self.assertIn('Module relocated: //old:thing -> //new:thing', result.messages)

    def test_duplicate_registration_is_an_error(self):
        fixture.write(self.root / 'dup' / 'BUILD.gn', 'openwave_module("x") {\n}\nopenwave_module("x") {\n}\n')
        result = self.scan()
        self.assertTrue(any('Duplicate module registration: //dup:x' in e for e in result.errors))

    def test_commented_marker_and_fixture_directories_do_not_register(self):
        fixture.write(self.root / 'notes' / 'BUILD.gn', '# openwave_module("ghost") {\ngroup("g") {\n}\n')
        fixture.write(self.root / 'third_party' / 'lib' / 'BUILD.gn', 'openwave_module("vendored") {\n}\n')
        result = self.scan()
        self.assertEqual(sorted(result.modules), ['//app:app'])

    def test_out_directory_is_never_scanned(self):
        fixture.write(self.root / 'out' / 'junk' / 'BUILD.gn', 'openwave_module("junk") {\n}\n')
        self.assertEqual(sorted(self.scan().modules), ['//app:app'])


class SourceChangeTests(ScannerCase):
    def test_untracked_new_source_is_seen_and_flagged_as_undeclared(self):
        self.scan()
        fixture.write(self.root / 'app' / 'extra.c', 'int extra(void) { return 1; }\n')
        result = self.scan()
        self.assertTrue(any('extra.c' in w and 'not declared' in w for w in result.warnings))
        self.assertTrue(result.structural_change)

    def test_declared_new_source_is_not_flagged(self):
        self.scan()
        fixture.write(self.root / 'app' / 'extra.c', 'int extra(void) { return 1; }\n')
        build = self.root / 'app' / 'BUILD.gn'
        build.write_text(build.read_text().replace('"util.c" ]', '"util.c", "extra.c" ]'))
        result = self.scan()
        self.assertEqual(result.warnings, [])

    def test_removed_declared_source_is_an_error(self):
        self.scan()
        (self.root / 'app' / 'util.c').unlink()
        result = self.scan()
        self.assertTrue(any('util.c' in e and 'still lists it' in e for e in result.errors))

    def test_uncommitted_edit_changes_the_dirty_digest_not_the_revision(self):
        first = self.scan()
        before = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())
        (self.root / 'app' / 'main.c').write_text('int main(void) { return 1; }\n')
        self.scan()
        after = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())
        self.assertEqual(before['repositories']['.']['head'], after['repositories']['.']['head'])
        self.assertNotEqual(before['repositories']['.']['dirty_digest'], after['repositories']['.']['dirty_digest'])

    def test_branch_change_is_recorded(self):
        self.scan()
        fixture.run('git', 'checkout', '-q', '-b', 'feature', cwd=self.root)
        result = self.scan()
        inventory = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())
        self.assertEqual(inventory['repositories']['.']['branch'], 'feature')
        self.assertTrue(any('revision changed' in line for line in result.log))

    def test_staged_rename_and_tracked_deletion_are_reflected(self):
        self.scan()
        fixture.run('git', 'mv', 'app/util.c', 'app/helpers.c', cwd=self.root)
        (self.root / 'app' / 'main.c').unlink()
        result = self.scan()
        log = '\n'.join(result.log)
        self.assertIn('source added app/helpers.c', log)
        self.assertIn('source removed app/util.c', log)
        self.assertIn('source removed app/main.c', log)
        files = json.loads(gzip.decompress((self.out / 'discovery' / 'source_files.json.gz').read_bytes()))
        self.assertNotIn('app/main.c', files['.'])


class RepositoryLayoutTests(ScannerCase):
    def test_nested_repository_and_worktree_and_submodule_kinds(self):
        nested = self.root / 'vendor' / 'inner'
        nested.mkdir(parents=True)
        fixture.write(nested / 'BUILD.gn', 'openwave_module("inner") {\n}\n')
        fixture.init_git(nested)
        worktree = Path(self.temp.name) / 'wt'
        fixture.run('git', 'worktree', 'add', '-q', '-b', 'wt', str(worktree), cwd=self.root)
        result = self.scan()
        inventory = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())['repositories']
        self.assertEqual(inventory['vendor/inner']['kind'], 'git')
        self.assertIn('//vendor/inner:inner', result.modules)
        wt_out = worktree / 'out'
        wt_result = scanner.Scanner(worktree, wt_out).scan()
        wt_inventory = json.loads((wt_out / 'discovery' / 'repository_inventory.json').read_text())['repositories']
        self.assertEqual(wt_inventory['.']['kind'], 'worktree')
        self.assertEqual(wt_inventory['.']['branch'], 'wt')
        self.assertEqual(sorted(wt_result.modules), ['//app:app'])

    def test_submodule_is_detected(self):
        sub = Path(self.temp.name) / 'subsrc'
        fixture.write(sub / 'BUILD.gn', 'openwave_module("subm") {\n}\n')
        fixture.init_git(sub)
        fixture.run('git', '-c', 'protocol.file.allow=always', 'submodule', 'add', '-q', str(sub), 'libs/subm', cwd=self.root)
        result = self.scan()
        inventory = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())['repositories']
        self.assertEqual(inventory['libs/subm']['kind'], 'submodule')
        self.assertIn('//libs/subm:subm', result.modules)

    def test_repo_only_directories_are_not_walked(self):
        big = self.root / 'linux'
        fixture.write(big / 'BUILD.gn', 'openwave_module("kernelish") {\n}\n')
        fixture.init_git(big)
        result = self.scan()
        self.assertNotIn('//linux:kernelish', result.modules)
        inventory = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())['repositories']
        self.assertFalse(inventory['linux']['scanned'])
        self.assertNotEqual(inventory['linux']['head'], 'unborn')

    def test_repo_tool_manifests_are_tracked(self):
        manifest = self.root.parent / '.repo'
        (manifest / 'manifests').mkdir(parents=True)
        (manifest / 'manifest.xml').write_text('<manifest/>\n')
        (manifest / 'manifests' / 'default.xml').write_text('<manifest><project name="a"/></manifest>\n')
        self.scan()
        inventory = json.loads((self.out / 'discovery' / 'source_inventory.json').read_text())
        self.assertEqual(sorted(inventory['manifests']), ['.repo/manifest.xml', '.repo/manifests/default.xml'])
        repos = json.loads((self.out / 'discovery' / 'repository_inventory.json').read_text())
        self.assertTrue(repos['repo_tool'])
        before = inventory['manifests']['.repo/manifests/default.xml']
        (manifest / 'manifests' / 'default.xml').write_text('<manifest><project name="b"/></manifest>\n')
        self.scan()
        after = json.loads((self.out / 'discovery' / 'source_inventory.json').read_text())
        self.assertNotEqual(before, after['manifests']['.repo/manifests/default.xml'])

    def test_invalid_git_metadata_is_an_error(self):
        broken = self.root / 'broken'
        broken.mkdir()
        (broken / '.git').write_text('not a gitdir pointer\n')
        result = self.scan()
        self.assertTrue(any('invalid .git metadata in broken' in e for e in result.errors))


class PlainDirectoryTests(ScannerCase):
    git = False

    def test_tree_without_git_is_scanned_by_the_filesystem(self):
        result = self.scan()
        self.assertEqual(sorted(result.modules), ['//app:app'])
        fixture.write(self.root / 'later' / 'BUILD.gn', 'openwave_module("later") {\n}\n')
        again = self.scan()
        self.assertIn('Discovered new module: later', again.messages)
        fixture.write(self.root / 'app' / 'new.c', 'int n;\n')
        third = self.scan()
        self.assertTrue(any('new.c' in w for w in third.warnings))
        (self.root / 'app' / 'new.c').unlink()
        self.assertTrue(any('source removed app/new.c' in l for l in self.scan().log))


class CacheTests(ScannerCase):
    def test_corrupted_caches_are_rebuilt_with_a_warning(self):
        first = self.scan()
        for name in ('scan_cache.json', 'source_inventory.json', 'repository_inventory.json'):
            (self.out / 'discovery' / name).write_text('{ not json')
        (self.out / 'discovery' / 'source_files.json.gz').write_bytes(b'garbage')
        result = self.scan()
        self.assertTrue(result.warnings)
        self.assertEqual(result.errors, [])
        self.assertEqual(result.registry_digest, first.registry_digest)
        self.assertTrue(json.loads((self.out / 'discovery' / 'source_inventory.json').read_text()))

    def test_wrong_schema_cache_is_discarded(self):
        self.scan()
        (self.out / 'discovery' / 'scan_cache.json').write_text(json.dumps({'schema': 99, 'dirs': {}, 'hashes': {}}))
        result = self.scan()
        self.assertTrue(result.cache_reset)
        self.assertEqual(sorted(result.modules), ['//app:app'])

    def test_cache_notices_modified_build_file_even_with_identical_size(self):
        self.scan()
        build = self.root / 'helper' / 'BUILD.gn'
        original = build.read_text()
        stat = build.stat()
        build.write_text(original.replace('helper', 'helpex'))
        os.utime(build, ns=(stat.st_atime_ns, stat.st_mtime_ns + 5_000_000))
        result = self.scan()
        self.assertNotEqual(result.build_files_digest, '')

    def test_rescan_ignores_the_cache(self):
        self.scan()
        result = self.scan(rescan=True)
        self.assertEqual(sorted(result.modules), ['//app:app'])


class DecisionTests(ScannerCase):
    def setUp(self):
        super().setUp()
        self.build_dir = self.root / 'out' / 'b'
        self.state = buildconfig.BuildState(self.out / 'discovery', 'out/b')

    def record_generation(self, result):
        self.build_dir.mkdir(parents=True, exist_ok=True)
        (self.build_dir / 'build.ninja').write_text('x')
        self.state.save(buildconfig.current_record(self.build_dir, result))

    def reasons(self, result, force=False):
        return buildconfig.regeneration_reasons(self.build_dir, result, buildconfig.BuildState(self.out / 'discovery', 'out/b'), force)

    def test_graph_unchanged_when_nothing_changed(self):
        self.record_generation(self.scan())
        self.assertEqual(self.reasons(self.scan()), [])

    def test_missing_build_dir_and_force(self):
        result = self.scan()
        self.assertIn('build directory has not been generated', self.reasons(result))
        self.record_generation(result)
        self.assertIn('--force-gn requested', self.reasons(self.scan(), force=True))

    def test_source_edit_does_not_regenerate(self):
        self.record_generation(self.scan())
        (self.root / 'app' / 'main.c').write_text('int main(void) { return 2; }\n')
        (self.root / 'app' / 'util.h').write_text('int util(void);\nint other(void);\n')
        self.assertEqual(self.reasons(self.scan()), [])

    def test_build_file_gni_and_args_changes_regenerate(self):
        self.record_generation(self.scan())
        (self.root / 'helper' / 'BUILD.gn').write_text('group("helper") {\n  deps = []\n}\n')
        self.assertIn('BUILD.gn or .gni files changed', self.reasons(self.scan()))
        self.record_generation(self.scan())
        fixture.write(self.root / 'gnlib' / 'extra.gni', 'x = 1\n')
        self.assertIn('BUILD.gn or .gni files changed', self.reasons(self.scan()))
        self.record_generation(self.scan())
        (self.build_dir / 'args.gn').write_text('foo = 1\n')
        self.assertIn('build arguments changed', self.reasons(self.scan()))

    def test_module_registry_change_regenerates(self):
        self.record_generation(self.scan())
        fixture.write(self.root / 'newmod' / 'BUILD.gn', 'openwave_module("newmod") {\n}\n')
        reasons = self.reasons(self.scan())
        self.assertIn('module registry changed', reasons)

    def test_manifest_change_reevaluates(self):
        manifest = self.root.parent / '.repo'
        manifest.mkdir()
        (manifest / 'manifest.xml').write_text('<manifest/>\n')
        self.record_generation(self.scan())
        self.assertEqual(self.reasons(self.scan()), [])
        (manifest / 'manifest.xml').write_text('<manifest><remote/></manifest>\n')
        self.assertIn('repository manifests changed', self.reasons(self.scan()))

    def test_branch_change_reevaluates(self):
        self.record_generation(self.scan())
        fixture.run('git', 'checkout', '-q', '-b', 'other', cwd=self.root)
        self.assertTrue(any('changed revision or branch' in r for r in self.reasons(self.scan())))

    def test_corrupted_state_file_is_detected(self):
        self.record_generation(self.scan())
        (self.out / 'discovery' / 'discovery_state.json').write_text('[[[')
        state = buildconfig.BuildState(self.out / 'discovery', 'out/b')
        self.assertTrue(state.corrupted)
        self.assertIsNone(state.record)


if __name__ == '__main__':
    unittest.main()
