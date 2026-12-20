import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
TOOL = TOOLS / 'kernel_tools.py'
sys.path.insert(0, str(TOOLS))
import kernel_tools

HOST_TOOLS_PRESENT = all(shutil.which(name) for name in ('make', 'git', 'bc', 'flex', 'bison', 'perl',
                                                       'openssl', 'gzip', 'depmod', 'head'))

MAKEFILE = r'''
O ?= .
MODE := $(shell cat mode 2>/dev/null)
CFGLV := $(shell sed -n 's/^CONFIG_LOCALVERSION="\(.*\)"/\1/p' $(O)/.config 2>/dev/null)
REL := 1.2.3$(CFGLV)$(LOCALVERSION)
OUTREL := $(if $(filter wrongrelease,$(MODE)),9.9.9,$(REL))

olddefconfig:
	@grep -v DROPME $(O)/.config > $(O)/.config.new; mv $(O)/.config.new $(O)/.config

kernelrelease:
	@echo $(REL)

bzImage:
	@echo toy-compile-line
	@echo verbose-level=$(V)
	@mkdir -p $(O)/arch/x86/boot $(O)/include/config
	@head -c 514 /dev/zero > $(O)/arch/x86/boot/bzImage
	@printf '$(if $(filter badmagic,$(MODE)),XXXX,HdrS)' >> $(O)/arch/x86/boot/bzImage
	@echo $(OUTREL) > $(O)/include/config/kernel.release
	@echo map > $(O)/System.map

Image:
	@mkdir -p $(O)/arch/arm64/boot $(O)/include/config
	@head -c 56 /dev/zero > $(O)/arch/arm64/boot/Image
	@printf 'ARMd' >> $(O)/arch/arm64/boot/Image
	@echo $(OUTREL) > $(O)/include/config/kernel.release
	@echo map > $(O)/System.map

modules:
	@mkdir -p $(O)/m
	@echo ko > $(O)/m/a.ko

modules_install:
	@mkdir -p $(INSTALL_MOD_PATH)/lib/modules/$(REL)/kernel
	@cp $(O)/m/a.ko $(INSTALL_MOD_PATH)/lib/modules/$(REL)/kernel/a.ko
	@echo dep > $(INSTALL_MOD_PATH)/lib/modules/$(REL)/modules.dep
	@ln -s /nowhere $(INSTALL_MOD_PATH)/lib/modules/$(REL)/build
	@ln -s /nowhere $(INSTALL_MOD_PATH)/lib/modules/$(REL)/source
'''

PATCH_ORIGINAL = 'int value = 1;\n'
PATCH_CHANGED = 'int value = 2;\n'


def feature_lines():
    return ''.join(f'CONFIG_{name}=y\n' for name in kernel_tools.REQUIRED_FEATURES)


class KernelToolTests(unittest.TestCase):
    def setUp(self):
        self.base = Path(tempfile.mkdtemp(prefix='kernel-tool-'))
        self.addCleanup(shutil.rmtree, self.base, ignore_errors=True)
        self.work = self.base / 'work'
        self.work.mkdir()
        self.source = self.base / 'linux'
        self.make_source()
        self.patch_dir = self.base / 'patches'
        self.patch_dir.mkdir()
        self.patch = self.patch_dir / '0001-change.patch'
        self.make_patch()
        self.llvm = self.base / 'llvm'
        self.make_llvm()
        self.config = self.base / 'kernel.config'
        self.config.write_text(feature_lines() + 'CONFIG_LOCALVERSION="-openwave"\nCONFIG_KERNEL_GZIP=y\n'
                               'CONFIG_DROPME=y\n# CONFIG_OFF is not set\n')

    def git(self, *arguments):
        subprocess.run(['git', '-C', str(self.source), *arguments], check=True, capture_output=True)

    def make_source(self):
        for relative in ('file.c', 'other.c', 'Documentation/doc.txt', 'arch/x86/x.c', 'arch/arm64/y.c',
                         'tools/testing/t.c', 'tools/objtool/o.c'):
            path = self.source / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(PATCH_ORIGINAL)
        (self.source / 'Makefile').write_text(MAKEFILE)
        self.git('init', '-q')
        self.git('config', 'user.email', 'test@example.invalid')
        self.git('config', 'user.name', 'test')
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'base')

    def make_patch(self):
        (self.source / 'file.c').write_text(PATCH_CHANGED)
        result = subprocess.run(['git', '-C', str(self.source), 'diff'], check=True, capture_output=True, text=True)
        self.patch.write_text(result.stdout)
        self.git('checkout', '--', 'file.c')

    def make_llvm(self):
        bin_dir = self.llvm / 'bin'
        bin_dir.mkdir(parents=True)
        for name in kernel_tools.REQUIRED_BINARIES:
            script = bin_dir / name
            script.write_text('#!/bin/sh\necho "fake clang version 21.1.8"\n')
            script.chmod(0o755)
        (self.llvm / '.archive-sha256').write_text('ab' * 32 + '\n')

    def tool(self, command, *extra, arch='x86_64', stamp=None, patches=True, fragments=(), localversion=None, commit_source=None):
        stamp = stamp or f'stamps/{command}'
        arguments = [sys.executable, str(TOOL), command, f'--source={self.source}',
                     f'--build={self.work / "build"}', f'--arch={arch}', f'--llvm-dir={self.llvm}',
                     '--jobs=1', f'--config={self.config}', f'--stamp={stamp}',
                     f'--log={self.work / "logs" / (command + ".log")}']
        if patches:
            arguments += [f'--patch={self.patch}', f'--patch-dir={self.patch_dir}']
        for fragment in fragments:
            arguments.append(f'--fragment={fragment}')
        if localversion is not None:
            arguments.append(f'--localversion={localversion}')
        if commit_source is not None:
            arguments.append(f'--commit-source={commit_source}')
        return subprocess.run(arguments + list(extra), cwd=self.work, capture_output=True, text=True)

    def ok(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def configure(self, **options):
        return self.ok(self.tool('configure', f'--report={self.work / "report.json"}', **options))

    def report(self):
        return json.loads((self.work / 'report.json').read_text())

    def build_all(self, **options):
        self.configure(**options)
        return self.ok(self.tool('build', f'--depfile={self.work / "kernel.d"}', **options))


@unittest.skipUnless(HOST_TOOLS_PRESENT, 'kernel host tools are not installed')
class PatchTests(KernelToolTests):
    def test_patch_applies_once_and_is_idempotent(self):
        self.ok(self.tool('patch'))
        self.assertEqual((self.source / 'file.c').read_text(), PATCH_CHANGED)
        first = (self.work / 'stamps/patch').read_text()
        self.ok(self.tool('patch'))
        self.assertEqual((self.work / 'stamps/patch').read_text(), first)
        self.assertEqual((self.source / 'file.c').read_text(), PATCH_CHANGED)

    def test_patch_refuses_an_undeclared_patch_in_the_directory(self):
        (self.patch_dir / '0002-extra.patch').write_text('')
        result = self.tool('patch')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('0002-extra.patch', result.stderr)

    def test_patch_refuses_changes_that_no_patch_explains(self):
        (self.source / 'other.c').write_text('int stray;\n')
        result = self.tool('patch')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('no declared patch explains', result.stderr)
        self.assertIn('other.c', result.stderr)

    def test_patch_reports_a_patch_that_does_not_apply(self):
        (self.source / 'file.c').write_text('int value = 7;\n')
        result = self.tool('patch')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('does not apply', result.stderr)


@unittest.skipUnless(HOST_TOOLS_PRESENT, 'kernel host tools are not installed')
class ConfigureTests(KernelToolTests):
    def test_configure_writes_the_config_and_reports_what_olddefconfig_dropped(self):
        result = self.configure()
        config = (self.work / 'build/.config').read_text()
        self.assertIn('CONFIG_SMP=y', config)
        self.assertNotIn('DROPME', config)
        dropped = [item['name'] for item in self.report()['changed_by_olddefconfig']]
        self.assertIn('DROPME', dropped)
        self.assertIn('DROPME', result.stdout)
        self.assertEqual(self.report()['compressor'], 'gzip')

    def test_configure_leaves_an_unchanged_config_untouched(self):
        self.configure()
        before = (self.work / 'build/.config').stat().st_mtime_ns
        result = self.configure()
        self.assertEqual((self.work / 'build/.config').stat().st_mtime_ns, before)
        self.assertIn('config unchanged', result.stdout)

    def test_configure_rewrites_when_the_config_changes(self):
        self.configure()
        before = (self.work / 'build/.config').stat().st_mtime_ns
        self.config.write_text(self.config.read_text() + 'CONFIG_NEWOPTION=y\n')
        self.configure()
        self.assertIn('CONFIG_NEWOPTION=y', (self.work / 'build/.config').read_text())
        self.assertNotEqual((self.work / 'build/.config').stat().st_mtime_ns, before)

    def test_configure_fails_when_a_required_feature_is_missing(self):
        self.config.write_text(self.config.read_text().replace('CONFIG_SMP=y\n', ''))
        result = self.tool('configure')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('CONFIG_SMP=y', result.stderr)

    def test_a_fragment_is_applied_and_an_ignored_fragment_option_fails(self):
        good = self.base / 'good.frag'
        good.write_text('CONFIG_EXTRA=y\n')
        self.configure(fragments=[good])
        self.assertIn('CONFIG_EXTRA=y', (self.work / 'build/.config').read_text())
        bad = self.base / 'bad.frag'
        bad.write_text('CONFIG_DROPME=y\n')
        result = self.tool('configure', fragments=[bad])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('was not applied', result.stderr)

    def test_requirements_file_is_enforced(self):
        requirements = self.base / 'requirements.txt'
        requirements.write_text('# comment\nCONFIG_NOT_THERE=y\n')
        result = self.tool('configure', f'--requirements={requirements}')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('CONFIG_NOT_THERE=y', result.stderr)

    def test_a_missing_llvm_tool_is_named(self):
        (self.llvm / 'bin/ld.lld').unlink()
        result = self.tool('configure')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('ld.lld', result.stderr)

    def test_an_unsupported_architecture_is_rejected(self):
        result = self.tool('configure', arch='riscv64')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('unsupported architecture', result.stderr)

    def test_identity_follows_inputs_and_not_the_build_directory(self):
        self.configure()
        first = self.report()['identity']
        shutil.rmtree(self.work / 'build')
        self.configure()
        self.assertEqual(self.report()['identity'], first)
        self.config.write_text(self.config.read_text() + 'CONFIG_OTHER=y\n')
        self.configure()
        self.assertNotEqual(self.report()['identity'], first)
        self.assertRegex(first, r'^[0-9a-f]{12}$')

    def test_a_custom_localversion_is_used_and_validated(self):
        self.configure(localversion='-custom1')
        self.assertEqual(self.report()['localversion'], '-custom1')
        result = self.tool('configure', localversion='bad version')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('invalid --localversion', result.stderr)


    def test_the_release_suffix_is_the_commit_id_of_the_commit_source(self):
        head = subprocess.run(['git', '-C', str(self.source), 'rev-parse', '--short=12', 'HEAD'],
                              check=True, capture_output=True, text=True).stdout.strip()
        self.configure(commit_source=str(self.source))
        self.assertEqual(self.report()['localversion'], '-' + head)
        self.assertEqual(self.report()['identity'], head)

    def test_a_new_commit_changes_the_suffix_and_a_custom_localversion_still_wins(self):
        self.configure(commit_source=str(self.source))
        first = self.report()['localversion']
        (self.source / 'extra.c').write_text('int extra;\n')
        self.git('add', 'extra.c')
        self.git('commit', '-q', '-m', 'extra')
        self.configure(commit_source=str(self.source))
        self.assertNotEqual(self.report()['localversion'], first)
        self.configure(commit_source=str(self.source), localversion='-custom2')
        self.assertEqual(self.report()['localversion'], '-custom2')

    def test_without_a_git_repository_the_suffix_falls_back_to_the_content_identity(self):
        plain = self.work / 'plain'
        plain.mkdir()
        self.configure(commit_source=str(plain))
        self.assertRegex(self.report()['localversion'], r'^-[0-9a-f]{12}$')
        self.configure()
        self.assertEqual(self.report()['localversion'], '-' + self.report()['identity'])


@unittest.skipUnless(HOST_TOOLS_PRESENT, 'kernel host tools are not installed')
class BuildTests(KernelToolTests):
    def test_build_produces_a_checked_image_a_manifest_and_a_trimmed_depfile(self):
        self.build_all()
        identity = self.report()['identity']
        record = json.loads((self.work / 'build/openwave-kernel.json').read_text())
        self.assertEqual(record['release'], f'1.2.3-openwave-{identity}')
        self.assertEqual(record['image'], 'arch/x86/boot/bzImage')
        self.assertEqual(record['arch'], 'x86_64')
        depfile = (self.work / 'kernel.d').read_text()
        self.assertTrue(depfile.startswith('stamps/build:'))
        for wanted in ('file.c', 'arch/x86/x.c', 'tools/objtool/o.c', 'Makefile', 'kernel.config',
                       '0001-change.patch'):
            self.assertIn(wanted, depfile)
        for unwanted in ('Documentation/doc.txt', 'arch/arm64/y.c', 'tools/testing/t.c', '/.git/'):
            self.assertNotIn(unwanted, depfile)

    def test_build_requires_a_configured_tree(self):
        result = self.tool('build')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('run configure first', result.stderr)

    def test_build_rejects_an_image_with_the_wrong_magic(self):
        self.configure()
        (self.source / 'mode').write_text('badmagic')
        result = self.tool('build')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('does not look like', result.stderr)

    def test_build_rejects_an_unexpected_release(self):
        self.configure()
        (self.source / 'mode').write_text('wrongrelease')
        result = self.tool('build')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('does not match', result.stderr)

    def test_a_failing_kbuild_step_shows_the_log_tail(self):
        self.configure()
        (self.source / 'Makefile').write_text(MAKEFILE.replace('bzImage:\n', 'bzImage:\n\t@echo boom >&2; exit 3\n', 1))
        result = self.tool('build')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('boom', result.stderr)
        self.assertIn('failed with status', result.stderr)

    def test_make_output_goes_only_to_the_log_unless_streaming(self):
        self.configure()
        result = self.ok(self.tool('build'))
        self.assertNotIn('toy-compile-line', result.stdout)
        log = (self.work / 'logs/build.log').read_text()
        self.assertIn('toy-compile-line', log)

    def test_streaming_shows_the_command_and_the_make_output_and_logs_them(self):
        self.configure()
        result = self.ok(self.tool('build', '--stream'))
        self.assertIn('toy-compile-line', result.stdout)
        self.assertIn('+ make -C', result.stdout)
        log = (self.work / 'logs/build.log').read_text()
        self.assertIn('toy-compile-line', log)
        self.assertIn('+ make -C', log)
        self.assertIn('# env: PATH=', log)
        self.assertNotIn('HOME', log)

    def test_the_log_records_the_exact_command_with_the_kernel_llvm_prefix(self):
        self.configure()
        self.ok(self.tool('build'))
        log = (self.work / 'logs/build.log').read_text()
        command = next(line for line in log.splitlines() if line.startswith('+ make'))
        self.assertIn(f'LLVM={self.llvm}/bin/', command)
        self.assertIn('ARCH=x86', command)
        self.assertIn('LOCALVERSION=-', command)
        self.assertTrue(command.rstrip().endswith('bzImage'))

    def test_verbose_passes_v1_to_kbuild(self):
        self.configure()
        self.ok(self.tool('build', '--verbose'))
        self.assertIn('verbose-level=1', (self.work / 'logs/build.log').read_text())
        self.ok(self.tool('build'))
        self.assertNotIn('verbose-level=1', (self.work / 'logs/build.log').read_text())

    def test_a_failing_streamed_step_does_not_repeat_the_output_on_stderr(self):
        self.configure()
        (self.source / 'Makefile').write_text(MAKEFILE.replace('bzImage:\n', 'bzImage:\n\t@echo boom; exit 3\n', 1))
        result = self.tool('build', '--stream')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('boom', result.stdout)
        self.assertNotIn('boom', result.stderr)
        self.assertIn('failed with status', result.stderr)

    def test_aarch64_uses_the_image_target_and_its_own_arch_directory(self):
        self.configure(arch='aarch64')
        self.ok(self.tool('build', f'--depfile={self.work / "kernel.d"}', arch='aarch64'))
        record = json.loads((self.work / 'build/openwave-kernel.json').read_text())
        self.assertEqual(record['image'], 'arch/arm64/boot/Image')
        depfile = (self.work / 'kernel.d').read_text()
        self.assertIn('arch/arm64/y.c', depfile)
        self.assertNotIn('arch/x86/x.c', depfile)


@unittest.skipUnless(HOST_TOOLS_PRESENT, 'kernel host tools are not installed')
class InstallTests(KernelToolTests):
    def test_modules_are_staged_without_build_links_and_replace_old_trees(self):
        self.build_all()
        target = self.work / 'modules'
        (target / 'stale').mkdir(parents=True)
        self.ok(self.tool('modules', f'--modules-dir={target}'))
        release = json.loads((self.work / 'build/openwave-kernel.json').read_text())['release']
        tree = target / 'lib/modules' / release
        self.assertTrue((tree / 'modules.dep').is_file())
        self.assertTrue((tree / 'kernel/a.ko').is_file())
        self.assertFalse((tree / 'build').exists() or (tree / 'build').is_symlink())
        self.assertFalse((tree / 'source').is_symlink())
        self.assertFalse((target / 'stale').exists())

    def test_install_copies_the_artifacts_and_records_their_digests(self):
        self.build_all()
        target = self.work / 'install'
        self.ok(self.tool('install', f'--install-dir={target}'))
        manifest = json.loads((target / 'manifest.json').read_text())
        for name, digest in manifest['files'].items():
            self.assertEqual(kernel_tools.common.file_digest(target / name), digest)
        self.assertEqual(sorted(manifest['files']), ['System.map', 'bzImage', 'config', 'kernel.release'])
        self.assertEqual((target / 'kernel.release').read_text().strip(), manifest['release'])
        self.assertEqual(oct((target / 'bzImage').stat().st_mode & 0o777), oct(0o644))

    def test_install_refuses_a_broken_image_and_keeps_the_old_install(self):
        self.build_all()
        target = self.work / 'install'
        self.ok(self.tool('install', f'--install-dir={target}'))
        before = (target / 'bzImage').read_bytes()
        (self.work / 'build/arch/x86/boot/bzImage').write_bytes(b'broken')
        result = self.tool('install', f'--install-dir={target}')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual((target / 'bzImage').read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
