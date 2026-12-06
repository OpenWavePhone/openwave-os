import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import progress


class ProgressTests(unittest.TestCase):
    def setUp(self):
        self.stream = io.StringIO()
        self.display = progress.Display('userspace', self.stream)

    def feed(self, *lines):
        for line in lines:
            self.display.feed(line)
        return self.stream.getvalue().splitlines()

    def test_ninja_status_shows_count_and_folder(self):
        shown = self.feed('@@n 1 4 Building CXX object appdeploy/CMakeFiles/appd.dir/main.cpp.o')
        self.assertEqual(shown, ['[1/4] Compiling userspace/appdeploy'])

    def test_planned_parts_are_in_the_total_from_the_start(self):
        shown = self.feed(
            '@@plan userspace 2',
            '@@plan userspace/daemons 3',
            '@@part userspace',
            '@@n 1 2 Building C object core/CMakeFiles/core.dir/a.c.o',
            '@@n 2 2 Linking C static library core/libcore.a',
            '@@part userspace/daemons',
            'clang -c main.c -o /nowhere/main.o',
        )
        self.assertTrue(shown[0].startswith('[0/5] '))
        self.assertTrue(shown[-1].startswith('[3/5] Compiling '))

    def test_warning_is_shown_above_the_next_status(self):
        shown = self.feed(
            '@@n 1 2 Building C object a/CMakeFiles/a.dir/a.c.o',
            'a.c:1:5: warning: unused variable',
            '    1 | int x;',
            '@@n 2 2 Linking C executable a/tool',
        )
        self.assertEqual(shown[1:3], ['a.c:1:5: warning: unused variable', '    1 | int x;'])
        self.assertEqual(shown[3], '[2/2] Linking userspace/tool')

    def test_ordinary_output_stays_out_of_the_terminal(self):
        shown = self.feed('-- Installing: /stage/a', '-- Installing: /stage/b', 'some generator chatter')
        self.display.close()
        self.assertEqual(shown, ['[0/0] Installing userspace'])

    def test_make_and_kbuild_lines_are_counted(self):
        self.assertEqual(progress.make_action('clang -O2 -c a.c -o out/a.o'), ('Compiling', 'out/a.o'))
        self.assertEqual(progress.make_action('clang a.o -o out/tool'), ('Linking', 'out/tool'))
        self.assertEqual(progress.make_action('  CC      kernel/fork.o'), ('Compiling', 'kernel/fork.o'))
        self.assertIsNone(progress.make_action('mkdir -p out'))


if __name__ == '__main__':
    unittest.main()
