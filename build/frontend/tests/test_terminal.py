import io
import re
import threading
import unittest

from build.frontend import logs, protocol, status, terminal
from build.frontend.tests import wire
from build.frontend.tests.screen import Screen, ScreenStream

ESCAPE = re.compile(r'\x1b\[[0-9;?]*[A-Za-z]')


def strip(text):
    return ESCAPE.sub('', text)


class DescriptionTests(unittest.TestCase):
    def test_label_suffix_is_removed_from_a_mnemonic_with_spaces(self):
        self.assertEqual(status.clean_description('target Qt: Ocean Browser //build/x:y(//build/toolchain:z)', ''),
                         'target Qt: Ocean Browser')

    def test_toolchain_descriptions_are_kept(self):
        self.assertEqual(status.clean_description('target C++: appd', ''), 'target C++: appd')
        self.assertEqual(status.clean_description('Install: /System/Services/appd', ''), 'Install: /System/Services/appd')

    def test_empty_description_falls_back_to_the_command(self):
        self.assertEqual(status.clean_description('', 'cp a b\nsecond'), 'cp a b')

    def test_tilde_inside_a_plain_description_is_not_touched(self):
        self.assertEqual(status.clean_description('COPY ~/a b', ''), 'COPY ~/a b')


class Collector(status.StatusOutput):
    def __init__(self):
        self.events = []

    def start_action(self, action, counts):
        self.events.append(('start', action.description, counts.total))

    def finish_action(self, result, counts):
        self.events.append(('finish', result.action.description, counts.finished, counts.failed))

    def message(self, level, text):
        self.events.append(('message', level, text))

    def finish(self, counts):
        self.events.append(('done', counts.finished))


class Broken(status.StatusOutput):
    def finish_action(self, result, counts):
        raise RuntimeError('boom')


class ManagerTests(unittest.TestCase):
    def feed(self, manager, *payloads):
        for payload in payloads:
            manager.handle(protocol.decode_status(payload))

    def test_counts_and_slots_follow_events(self):
        collector = Collector()
        manager = status.StatusManager([collector])
        self.feed(manager, wire.total_edges(3), wire.edge_started(0, 'target C++: a'),
                  wire.edge_started(1, 'target C++: b'), wire.edge_finished(0), wire.edge_started(2, 'host Link: c'))
        self.assertEqual(manager.counts().running, 2)
        self.assertEqual(manager.running[2].slot, 0)
        self.feed(manager, wire.edge_finished(1), wire.edge_finished(2, status=1, output='bad'), wire.build_finished())
        self.assertEqual(manager.finished, 3)
        self.assertEqual(manager.failed, 1)
        self.assertEqual(collector.events[-1], ('finish', 'host Link: c', 3, 1))

    def test_a_broken_output_is_dropped_and_others_keep_working(self):
        collector = Collector()
        errors = []
        manager = status.StatusManager([Broken(), collector], on_output_error=errors.append)
        self.feed(manager, wire.total_edges(2), wire.edge_started(0, 'a'), wire.edge_finished(0),
                  wire.edge_started(1, 'b'), wire.edge_finished(1))
        self.assertEqual(len(errors), 1)
        self.assertEqual([e[0] for e in collector.events].count('finish'), 2)

    def test_finish_for_an_unknown_edge_is_ignored(self):
        manager = status.StatusManager([Collector()])
        self.feed(manager, wire.edge_finished(77))
        self.assertEqual(manager.unknown_finishes, 1)
        self.assertEqual(manager.finished, 0)

    def test_cancel_running_reports_actions_as_failed(self):
        collector = Collector()
        manager = status.StatusManager([collector])
        self.feed(manager, wire.total_edges(1), wire.edge_started(0, 'a'))
        manager.cancel_running('ninja died')
        self.assertEqual(manager.failed, 1)
        self.assertFalse(manager.running)


class Frame:
    pass


def smart(size=(60, 20), **options):
    stream = io.StringIO()
    holder = {'size': size}
    output = terminal.SmartOutput(stream, size_provider=lambda: holder['size'], install_signals=False, **options)
    return output, stream, holder


def make_action(id, text, started=None):
    action = status.Action(id, text, 'cmd', [], [], False, 0)
    if started is not None:
        action.started = started
    return action


def make_result(action, failed=False, output=''):
    return status.ActionResult(action, 1 if failed else 0, output, 1000)


class SmartTests(unittest.TestCase):
    def tearDown(self):
        pass

    def test_first_line_shows_progress_and_table_shows_timers(self):
        output, stream, _ = smart()
        a = make_action(1, 'target C++: appd', started=__import__('time').monotonic() - 12)
        b = make_action(2, 'target SharedLib: libhalf.so', started=__import__('time').monotonic() - 24)
        output.start_action(a, status.Counts(10, 0, 1, 0))
        output.start_action(b, status.Counts(10, 0, 2, 0))
        done = make_action(3, 'target C++: libappdeploy')
        output.finish_action(make_result(done), status.Counts(10, 3, 2, 0))
        with output.lock:
            output.draw_table()
        text = strip(stream.getvalue())
        self.assertIn('[ 30% 3/10] target C++: libappdeploy', text)
        self.assertIn('[ 0:12 ] target C++: appd', text)
        self.assertIn('[ 0:24 ] target SharedLib: libhalf.so', text)
        output.finish(status.Counts(10, 3, 0, 0))

    def test_progress_line_stays_pinned_above_the_timers_after_output(self):
        output, stream, _ = smart(size=(60, 12))
        running = make_action(1, 'target Qt: slow')
        output.start_action(running, status.Counts(10, 0, 1, 0))
        done = make_action(2, 'target C++: appd')
        output.finish_action(make_result(done, output='appd: 5 entries unchanged\n'), status.Counts(10, 4, 1, 0))
        stream.truncate(0)
        stream.seek(0)
        with output.lock:
            output.draw_table()
        draw = strip(stream.getvalue())
        self.assertLess(draw.index('[ 40% 4/10] target C++: appd'), draw.index('target Qt: slow'))
        rows = [part for part in stream.getvalue().split('\x1b[') if part.endswith('H') or 'H' in part[:6]]
        self.assertEqual(rows[0].split('H')[0], '%d;1' % (12 - output.table_height + 1))
        output.finish(status.Counts(10, 4, 1, 0))

    def test_output_is_printed_with_its_action_line_and_never_over_the_pinned_row(self):
        output, stream, _ = smart(size=(60, 12))
        done = make_action(2, 'target C++: appd')
        stream.truncate(0)
        stream.seek(0)
        output.finish_action(make_result(done, output='appd: 5 entries unchanged\n'), status.Counts(10, 4, 1, 0))
        text = strip(stream.getvalue())
        self.assertIn('[ 40% 4/10] target C++: appd\nappd: 5 entries unchanged', text)
        self.assertNotIn('unchanged\n', text)
        stream.truncate(0)
        stream.seek(0)
        output.print_raw('second')
        self.assertEqual(strip(stream.getvalue()), '\nsecond')
        output.finish(status.Counts(10, 4, 0, 0))

    def test_finish_leaves_the_last_progress_line_in_the_scrollback(self):
        output, stream, _ = smart(size=(60, 12))
        done = make_action(2, 'Install: appd')
        output.finish_action(make_result(done), status.Counts(3, 3, 0, 0))
        stream.truncate(0)
        stream.seek(0)
        output.finish(status.Counts(3, 3, 0, 0))
        text = stream.getvalue()
        self.assertIn('[100% 3/3] Install: appd\n', strip(text))
        self.assertGreater(text.index('[100% 3/3]'), text.index('\x1b[r'))

    def test_table_height_follows_terminal_height_and_clamps(self):
        output, _, _ = smart(size=(80, 8))
        self.assertEqual(output.table_height, 2)
        output.finish(status.Counts(0, 0, 0, 0))
        output, _, _ = smart(size=(80, 100))
        self.assertEqual(output.table_height, 10)
        output.finish(status.Counts(0, 0, 0, 0))
        output, _, _ = smart(size=(80, 2))
        self.assertEqual(output.table_height, 1)
        output.finish(status.Counts(0, 0, 0, 0))

    def test_more_running_actions_than_rows_shows_only_the_first_rows(self):
        output, stream, _ = smart(size=(60, 12))
        for index in range(8):
            output.start_action(make_action(index, 'action %d' % index), status.Counts(8, 0, index + 1, 0))
        with output.lock:
            stream.truncate(0)
            stream.seek(0)
            output.draw_table()
        text = strip(stream.getvalue())
        self.assertIn('action 1', text)
        self.assertNotIn('action 2', text)
        output.finish(status.Counts(8, 0, 0, 0))

    def test_long_lines_are_elided_to_the_terminal_width(self):
        output, stream, _ = smart(size=(30, 12))
        output.start_action(make_action(1, 'x' * 100), status.Counts(1, 0, 1, 0))
        with output.lock:
            stream.truncate(0)
            stream.seek(0)
            output.draw_table()
        self.assertLessEqual(strip(stream.getvalue()).count('x'), 30 + 30 - len('[ 0:00 ] ') - len('[  0% 0/1] '))
        output.finish(status.Counts(1, 0, 0, 0))

    def test_resize_changes_margins_and_pans_when_the_table_grows(self):
        output, stream, holder = smart(size=(60, 20))
        self.assertEqual(output.table_height, 5)
        holder['size'] = (60, 40)
        output.on_winch(0, None)
        self.assertEqual(output.table_height, 10)
        self.assertIn('\x1b[1;30r', stream.getvalue())
        holder['size'] = (60, 16)
        before = stream.getvalue()
        output.on_winch(0, None)
        self.assertEqual(output.table_height, 4)
        self.assertIn('\x1b[1;12r', stream.getvalue()[len(before):])
        output.finish(status.Counts(0, 0, 0, 0))

    def test_failure_clears_the_status_line_first_and_prints_command_and_output(self):
        output, stream, _ = smart()
        action = make_action(1, 'target C: broken')
        output.start_action(action, status.Counts(2, 0, 1, 1))
        output.finish_action(make_result(action, failed=True, output='error: nope\n'), status.Counts(2, 1, 0, 1))
        text = strip(stream.getvalue())
        self.assertIn('FAILED: target C: broken\ncmd\nerror: nope', text)
        output.finish(status.Counts(2, 1, 0, 1))

    def test_ninja_diagnostics_clear_the_region_before_printing(self):
        output, stream, _ = smart()
        done = make_action(1, 'a')
        output.finish_action(make_result(done), status.Counts(1, 1, 0, 0))
        stream.truncate(0)
        stream.seek(0)
        output.message(protocol.LEVEL_WARNING, 'something odd')
        self.assertTrue(stream.getvalue().startswith('ninja: warning: something odd'))
        self.assertNotIn('[100%', stream.getvalue())
        output.finish(status.Counts(1, 1, 0, 0))

    def test_finish_restores_margins_and_cursor_and_is_idempotent(self):
        output, stream, _ = smart()
        output.finish(status.Counts(0, 0, 0, 0))
        text = stream.getvalue()
        self.assertTrue(text.rstrip().endswith('\x1b[?25h'))
        self.assertIn('\x1b[r', text)
        size = len(text)
        output.finish(status.Counts(0, 0, 0, 0))
        self.assertEqual(len(stream.getvalue()), size)

    def test_restore_after_an_interrupt_shows_the_cursor(self):
        output, stream, _ = smart()
        output.restore()
        self.assertTrue(stream.getvalue().rstrip().endswith('\x1b[?25h'))

    def test_no_color_option_has_no_colour_sequences(self):
        output, stream, _ = smart(color=False)
        output.start_action(make_action(1, 'a', started=__import__('time').monotonic() - 70), status.Counts(1, 0, 1, 0))
        with output.lock:
            output.draw_table()
        self.assertNotIn('\x1b[31m', stream.getvalue())
        self.assertNotIn('\x1b[1m', stream.getvalue())
        output.finish(status.Counts(1, 0, 0, 0))

    def test_old_actions_are_highlighted(self):
        output, stream, _ = smart()
        output.start_action(make_action(1, 'slow', started=__import__('time').monotonic() - 65), status.Counts(1, 0, 1, 0))
        with output.lock:
            output.draw_table()
        self.assertIn('\x1b[31m', stream.getvalue())
        output.finish(status.Counts(1, 0, 0, 0))

    def test_timers_refresh_without_any_ninja_event(self):
        output, stream, _ = smart()
        output.start_action(make_action(1, 'tick'), status.Counts(1, 0, 1, 0))
        before = len(stream.getvalue())
        deadline = __import__('time').monotonic() + 3.5
        while len(stream.getvalue()) == before and __import__('time').monotonic() < deadline:
            __import__('time').sleep(0.1)
        self.assertGreater(len(stream.getvalue()), before)
        output.finish(status.Counts(1, 0, 0, 0))

    def test_concurrent_writers_do_not_interleave_inside_a_line(self):
        output, stream, _ = smart()
        barrier = threading.Barrier(4)

        def worker(index):
            barrier.wait()
            for number in range(50):
                output.print_raw('worker-%d line-%03d' % (index, number))

        threads = [threading.Thread(target=worker, args=(i,)) for i in range(4)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        output.finish(status.Counts(0, 0, 0, 0))
        lines = [l for l in strip(stream.getvalue()).replace('\r', '\n').split('\n') if l.startswith('worker')]
        self.assertEqual(len(lines), 200)
        for line in lines:
            self.assertRegex(line, r'^worker-\d line-\d{3}$')


def screen_smart(size=(60, 14), **options):
    screen = Screen(*size)
    stream = ScreenStream(screen)
    holder = {'size': size}
    output = terminal.SmartOutput(stream, size_provider=lambda: holder['size'], install_signals=False, **options)
    return output, screen, stream, holder


def console_action(id, text):
    action = status.Action(id, text, 'cmd', [], [], True, 0)
    return action


class ConsoleTests(unittest.TestCase):
    def test_the_table_stays_pinned_while_a_console_job_runs(self):
        output, screen, stream, _ = screen_smart()
        quick = make_action(1, 'target C++: appd')
        output.start_action(quick, status.Counts(6, 0, 1, 0))
        output.finish_action(make_result(quick), status.Counts(6, 1, 0, 0))
        kernel = console_action(2, 'target Kernel: Linux')
        output.start_action(kernel, status.Counts(6, 1, 1, 0))
        with output.lock:
            output.draw_table()
        lines = screen.lines()
        height = output.table_height
        pinned = lines[screen.rows - height:]
        self.assertTrue(pinned[0].startswith('[ 16% 1/6] target Kernel: Linux'), pinned)
        self.assertTrue(any(line.startswith('[ 0:') and 'target Kernel: Linux' in line for line in pinned), pinned)
        self.assertEqual(screen.bottom, screen.rows - height - 1)
        output.finish(status.Counts(6, 1, 1, 0))

    def test_output_written_by_the_job_scrolls_above_the_pinned_table(self):
        output, screen, stream, _ = screen_smart()
        kernel = console_action(1, 'target Kernel: Linux')
        output.start_action(kernel, status.Counts(4, 0, 1, 0))
        for number in range(30):
            output.print_raw('  CC      mm/file%d.o\n' % number)
        with output.lock:
            output.draw_table()
        lines = screen.lines()
        height = output.table_height
        scroll = '\n'.join(lines[:screen.rows - height])
        pinned = lines[screen.rows - height:]
        self.assertIn('mm/file29.o', scroll)
        self.assertNotIn('mm/file29.o', '\n'.join(pinned))
        self.assertTrue(any(line.startswith('[ 0:') and 'target Kernel: Linux' in line for line in pinned), pinned)
        self.assertGreater(screen.scrolled, 0)
        output.finish(status.Counts(4, 0, 1, 0))

    def test_the_table_returns_when_the_job_finishes(self):
        output, screen, stream, _ = screen_smart()
        other = make_action(1, 'target Qt: slow', started=__import__('time').monotonic() - 5)
        output.start_action(other, status.Counts(6, 0, 1, 0))
        kernel = console_action(2, 'target Kernel: Linux')
        output.start_action(kernel, status.Counts(6, 0, 2, 0))
        for number in range(20):
            screen.feed('  CC      kernel/file%d.o\n' % number)
        output.finish_action(make_result(kernel), status.Counts(6, 1, 1, 0))
        with output.lock:
            output.draw_table()
        lines = screen.lines()
        height = output.table_height
        pinned = lines[screen.rows - height:]
        self.assertTrue(pinned[0].startswith('[ 16% 1/6] target Kernel: Linux'), pinned)
        self.assertTrue(any('target Qt: slow' in line and line.startswith('[ 0:') for line in pinned), pinned)
        self.assertIn('kernel/file19.o', '\n'.join(lines[:screen.rows - height]))
        self.assertEqual(screen.top, 0)
        self.assertEqual(screen.bottom, screen.rows - height - 1)
        output.finish(status.Counts(6, 1, 1, 0))

    def test_a_failed_console_job_prints_its_failure_after_the_table_returns(self):
        output, screen, stream, _ = screen_smart()
        kernel = console_action(1, 'target Kernel: Linux')
        output.start_action(kernel, status.Counts(3, 0, 1, 0))
        screen.feed('make: *** boom\n')
        output.finish_action(make_result(kernel, failed=True, output='kernel: build failed\n'), status.Counts(3, 1, 0, 1))
        text = screen.text()
        self.assertIn('FAILED: target Kernel: Linux', text)
        self.assertIn('kernel: build failed', text)
        self.assertIn('make: *** boom', text)
        output.finish(status.Counts(3, 1, 0, 1))

    def test_other_actions_finishing_during_a_console_job_print_whole_lines(self):
        output, screen, stream, _ = screen_smart()
        kernel = console_action(1, 'target Kernel: Linux')
        other = make_action(2, 'target Config: userspace')
        output.start_action(other, status.Counts(5, 0, 1, 0))
        output.start_action(kernel, status.Counts(5, 0, 2, 0))
        output.finish_action(make_result(other, output='config: 4 entries unchanged\n'), status.Counts(5, 1, 1, 0))
        text = screen.text()
        self.assertIn('config: 4 entries unchanged', text)
        self.assertIn('[ 20% 1/5] target Config: userspace', text)
        output.finish_action(make_result(kernel), status.Counts(5, 2, 0, 0))
        output.finish(status.Counts(5, 2, 0, 0))

    def test_cancelled_console_jobs_restore_the_screen(self):
        output, screen, stream, _ = screen_smart()
        manager = status.StatusManager([output])
        manager.handle(protocol.decode_status(wire.total_edges(2)))
        manager.handle(protocol.decode_status(wire.edge_started(1, 'target Kernel: Linux //build/kernel:kernel(//x)', console=True)))
        manager.cancel_running('interrupted')
        manager.finish()
        self.assertEqual(screen.top, 0)
        self.assertEqual(screen.bottom, screen.rows - 1)

    def test_plain_output_prints_the_header_when_a_console_job_starts(self):
        stream = io.StringIO()
        output = terminal.PlainOutput(stream)
        kernel = console_action(1, 'target Kernel: Linux')
        output.start_action(kernel, status.Counts(4, 1, 1, 0))
        self.assertEqual(stream.getvalue(), '[ 25% 1/4] target Kernel: Linux\n')
        output.finish_action(make_result(kernel), status.Counts(4, 2, 0, 0))
        self.assertEqual(stream.getvalue().count('target Kernel: Linux'), 1)

    def test_plain_output_prints_a_failed_console_job_once(self):
        stream = io.StringIO()
        output = terminal.PlainOutput(stream)
        kernel = console_action(1, 'target Kernel: Linux')
        output.start_action(kernel, status.Counts(4, 0, 1, 0))
        output.finish_action(make_result(kernel, failed=True, output='kernel: failed\n'), status.Counts(4, 1, 0, 1))
        self.assertEqual(stream.getvalue().count('FAILED: target Kernel: Linux'), 1)


class PlainTests(unittest.TestCase):
    def test_plain_output_has_no_escape_sequences_and_conventional_lines(self):
        stream = io.StringIO()
        output = terminal.PlainOutput(stream)
        done = make_action(1, 'target C++: appd')
        output.finish_action(make_result(done), status.Counts(12480, 2372, 0, 0))
        output.message(protocol.LEVEL_INFO, 'no work to do.')
        failed = make_action(2, 'target C: bad')
        output.finish_action(make_result(failed, failed=True, output='boom'), status.Counts(12480, 2372, 0, 1))
        text = stream.getvalue()
        self.assertNotIn('\x1b', text)
        self.assertIn('[ 19% 2372/12480] target C++: appd', text)
        self.assertIn('ninja: no work to do.', text)
        self.assertIn('FAILED: target C: bad', text)

    def test_quiet_mode_prints_only_problems(self):
        stream = io.StringIO()
        output = terminal.PlainOutput(stream, quiet=True)
        output.finish_action(make_result(make_action(1, 'fine')), status.Counts(1, 1, 0, 0))
        output.message(protocol.LEVEL_INFO, 'chatter')
        output.message(protocol.LEVEL_ERROR, 'bad')
        self.assertEqual(stream.getvalue(), 'ninja: error: bad\n')

    def test_interactive_detection(self):
        self.assertFalse(terminal.interactive_stream(io.StringIO()))
        self.assertFalse(terminal.interactive_stream(io.StringIO(), force_plain=True))


class LogTests(unittest.TestCase):
    def test_redaction_hides_secrets(self):
        text = logs.redact('curl --token=abc123 -H "Authorization: Bearer xyz" https://user:pw@host/p password=hunter2')
        for secret in ('abc123', 'xyz', ':pw@', 'hunter2'):
            self.assertNotIn(secret, text)
        self.assertIn('https://user:<redacted>@host/p', text)

    def test_sensitive_environment_is_filtered(self):
        env = logs.safe_environment({'PATH': '/bin', 'GITHUB_TOKEN': 'x', 'API_KEY': 'y', 'HOME': '/h', 'DB_PASSWORD': 'z'})
        self.assertEqual(sorted(env), ['HOME', 'PATH'])


if __name__ == '__main__':
    unittest.main()
