import os
import shutil
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
BUILD = REPO / 'build'


def run(*command, cwd=None, check=True):
    return subprocess.run([str(part) for part in command], cwd=cwd, capture_output=True, text=True, check=check)


def write(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def make_project(root, git=True):
    root = Path(root)
    root.mkdir(parents=True, exist_ok=True)
    write(root / '.gn', 'buildconfig = "//BUILDCONFIG.gn"\nscript_executable = "python3"\n')
    write(root / 'BUILDCONFIG.gn', 'import("//gnlib/clang_toolchain.gni")\nimport("//templates/module.gni")\n'
          'set_default_toolchain("//:tc")\n')
    (root / 'gnlib').mkdir()
    shutil.copy(BUILD / 'toolchain' / 'clang_toolchain.gni', root / 'gnlib' / 'clang_toolchain.gni')
    (root / 'templates').mkdir()
    shutil.copy(BUILD / 'templates' / 'module.gni', root / 'templates' / 'module.gni')
    (root / 'modules').mkdir()
    shutil.copy(BUILD / 'modules' / 'BUILD.gn', root / 'modules' / 'BUILD.gn')
    write(root / 'BUILD.gn', 'import("//gnlib/clang_toolchain.gni")\n'
          'clang_toolchain("tc") {\n  side = "host"\n  cc = "cc"\n  cxx = "c++"\n  ar = "ar"\n'
          '  toolchain_args = {}\n}\n'
          'group("default") {\n  deps = [ "//modules" ]\n}\n')
    write(root / 'app' / 'BUILD.gn', 'openwave_module("app") {\n  deps = [ ":appexe" ]\n}\n\n'
          'executable("appexe") {\n  sources = [ "main.c", "util.c" ]\n}\n')
    write(root / 'app' / 'main.c', '#include "util.h"\nint main(void) { return util(); }\n')
    write(root / 'app' / 'util.c', '#include "util.h"\nint util(void) { return 0; }\n')
    write(root / 'app' / 'util.h', 'int util(void);\n')
    write(root / 'helper' / 'BUILD.gn', 'group("helper") {\n}\n')
    write(root / '.gitignore', 'out/\n')
    if git:
        init_git(root)
    return root


def init_git(path):
    run('git', 'init', '-q', '-b', 'main', cwd=path)
    run('git', 'config', 'user.email', 'test@example.invalid', cwd=path)
    run('git', 'config', 'user.name', 'test', cwd=path)
    run('git', 'add', '-A', cwd=path)
    run('git', 'commit', '-q', '-m', 'init', cwd=path)


def tools():
    gn = None
    for candidate in (os.environ.get('OPENWAVE_GN'), str(Path.home() / 'Projects' / 'gn' / 'out' / 'gn'),
                      str(REPO / 'out' / 'gn' / 'gn')):
        if candidate and Path(candidate).is_file():
            gn = candidate
            break
    ninja = None
    for candidate in (os.environ.get('OPENWAVE_NINJA'), str(REPO / 'out' / 'frontend' / 'aosp-ninja' / 'bin' / 'ninja')):
        if candidate and Path(candidate).is_file():
            ninja = candidate
            break
    return gn, ninja


def add_slow_module(root, seconds=60):
    write(root / 'slow' / 'sleep.py', 'import sys, time\ntime.sleep(float(sys.argv[1]))\nopen(sys.argv[2], "w").write("done")\n')
    write(root / 'slow' / 'BUILD.gn', 'openwave_module("slow") {\n  deps = [ ":sleeper" ]\n}\n\n'
          'action("sleeper") {\n  mnemonic = "target Sleep: sleeper"\n  script = "sleep.py"\n'
          '  outputs = [ "$target_gen_dir/sleeper.stamp" ]\n'
          '  args = [ "%s", rebase_path(outputs[0], root_build_dir) ]\n}\n' % seconds)


def add_failing_module(root):
    write(root / 'broken' / 'BUILD.gn', 'openwave_module("broken") {\n  deps = [ ":brokenexe" ]\n}\n\n'
          'executable("brokenexe") {\n  sources = [ "bad.c" ]\n}\n')
    write(root / 'broken' / 'bad.c', 'int main(void) { return missing_symbol_here(; }\n')


def add_console_module(root, lines=12, delay=0.25):
    root = Path(root)
    with open(root / 'BUILD.gn', 'a') as stream:
        stream.write('\npool("console") {\n  depth = 1\n}\n')
    write(root / 'loud' / 'loud.py', 'import sys, time\nfor number in range(int(sys.argv[1])):\n'
          '    print("line %d" % number, flush=True)\n    time.sleep(float(sys.argv[2]))\n'
          'open(sys.argv[3], "w").write("done")\n')
    write(root / 'loud' / 'BUILD.gn', 'openwave_module("loud") {\n  deps = [ ":louder" ]\n}\n\n'
          'action("louder") {\n  mnemonic = "target Console: loud job"\n  script = "loud.py"\n'
          '  pool = "//:console($default_toolchain)"\n'
          '  outputs = [ "$target_gen_dir/louder.stamp" ]\n'
          '  args = [ "%d", "%s", rebase_path(outputs[0], root_build_dir) ]\n}\n' % (lines, delay))
