from pathlib import Path
import base64
import importlib.util
from unittest import mock
import types
import sys
import os
import struct
import tempfile
import unittest
import zlib

SOURCE = Path(__file__).resolve().parents[1] / 'android_apps.py'
spec = importlib.util.spec_from_file_location('android_apps', SOURCE)
apps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(apps)


def png(width, height):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    raw = b''.join(b'\0' + b'\0\0\0' * width for _ in range(height))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def entry(package, name='App', categories=('android.intent.category.LAUNCHER',)):
    return {'packageName': package, 'name': name, 'categories': list(categories)}


class AndroidAppsTests(unittest.TestCase):
    def test_package_names(self):
        for good in ('com.android.deskclock', 'org.lineageos.etar', 'a.b', 'x_1.y_2'):
            self.assertTrue(apps.valid_package(good), good)
        for bad in ('', 'deskclock', 'a.b\n', 'a.b\r', '.a.b', 'a..b', '1a.b', 'a.1b', 'a.b/c', 'a.b;c', 'a.b ', '../a.b',
                    'a.' + 'b' * 120, None, 3):
            self.assertFalse(apps.valid_package(bad), bad)

    def test_names_are_bounded_and_printable(self):
        self.assertEqual(apps.clean_name('Clock\n\x1b[31m'), 'Clock[31m')
        self.assertEqual(len(apps.clean_name('x' * 500)), apps.MAX_NAME)
        self.assertEqual(apps.clean_name(None), '')

    def test_catalogue_keeps_only_valid_launchable_unique_visible_apps(self):
        result = apps.catalogue([
            entry('com.android.deskclock', 'Clock'),
            entry('com.android.deskclock', 'Duplicate'),
            entry('com.android.launcher3', 'Home'),
            entry('org.lineageos.setupwizard'),
            entry('com.example.service', categories=()),
            entry('../../etc', 'Evil'),
            entry('com.android.settings', '\x00'),
        ], icon_reader=lambda package: b'')
        self.assertEqual([e['package'] for e in result], ['com.android.deskclock', 'com.android.settings'])
        self.assertEqual(result[0]['name'], 'Clock')
        self.assertEqual(result[1]['name'], 'com.android.settings')

    def test_handlers_are_parsed_and_validated(self):
        text = 'org.mozilla.firefox=https,http;com.example.mail=mailto,evil;../x=http;com.example.none=;org.lineageos.setupwizard=http'
        self.assertEqual(apps.parse_handlers(text), {'org.mozilla.firefox': ['http', 'https'], 'com.example.mail': ['mailto']})
        self.assertEqual(apps.parse_handlers(None), {})
        self.assertEqual(apps.parse_handlers('a.b=http;' * 10000), {})

    def test_catalogue_adds_schemes_only_for_known_handlers(self):
        result = apps.catalogue([entry('org.mozilla.firefox', 'Firefox'), entry('com.android.deskclock', 'Clock')],
                                icon_reader=lambda package: b'', handlers={'org.mozilla.firefox': ['http', 'https']})
        by_package = {e['package']: e for e in result}
        self.assertEqual(by_package['org.mozilla.firefox']['schemes'], ['http', 'https'])
        self.assertNotIn('schemes', by_package['com.android.deskclock'])

    def test_only_apps_that_are_not_part_of_android_are_removable(self):
        class Packages:
            def is_system(self, package): return package.startswith('com.android.')

        names = ['org.a.one', 'com.android.clock', 'org.lineageos.setupwizard', '../x']
        self.assertEqual(apps.removable_packages(Packages(), names), {'org.a.one'})

    def test_catalogue_marks_only_removable_apps(self):
        result = apps.catalogue([entry('org.mozilla.firefox', 'Firefox'), entry('com.android.deskclock', 'Clock')],
                                icon_reader=lambda package: b'', removable={'org.mozilla.firefox'})
        by_package = {e['package']: e for e in result}
        self.assertTrue(by_package['org.mozilla.firefox']['removable'])
        self.assertNotIn('removable', by_package['com.android.deskclock'])

    ASKING = (9, 'com.android.packageinstaller/com.android.packageinstaller.UninstallerActivity')
    BEHIND = (1, apps.FALLBACK_HOME)

    def remove(self, fronts, installed=lambda polls: True):
        state = {'polls': 0}
        steps = iter(fronts)
        last = [None]

        class Platform:
            def remove(self, package): pass

            def apps(self):
                state['polls'] += 1
                return [{'packageName': 'org.a.one'}] if installed(state['polls']) else []

        class Tasks:
            def front(self):
                last[0] = next(steps, last[0])
                if isinstance(last[0], Exception):
                    raise last[0]
                return last[0]

        ticks = iter(range(0, 10000))
        return apps.remove_package(Platform(), Tasks(), 'org.a.one', sleep=lambda seconds: None,
                                   clock=lambda: next(ticks))

    def test_remove_succeeds_when_the_package_disappears(self):
        self.assertEqual(self.remove([self.ASKING], installed=lambda polls: polls < 3), {'removed': True})

    def test_closing_the_question_without_removing_is_a_cancel(self):
        self.assertEqual(self.remove([self.BEHIND, self.ASKING, self.ASKING, self.BEHIND]),
                         {'removed': False, 'cancelled': True})

    def test_a_removal_that_finishes_after_the_question_is_not_a_cancel(self):
        self.assertEqual(self.remove([self.ASKING, self.BEHIND], installed=lambda polls: polls < 4),
                         {'removed': True})

    def test_remove_reports_that_android_never_asked(self):
        result = self.remove([self.BEHIND])
        self.assertEqual(result['detail'], 'Android did not ask for confirmation')

    def test_remove_gives_up_on_an_unanswered_question(self):
        result = self.remove([self.ASKING, apps.Failure('gone'), None])
        self.assertEqual(result['detail'], 'Android did not answer in time')

    def test_remove_reports_android_rejecting_the_call(self):
        class Platform:
            def remove(self, package): raise apps.Failure('Android rejected transaction 13 (-1)')

        result = apps.remove_package(Platform(), None, 'org.a.one')
        self.assertEqual(result, {'removed': False, 'detail': 'Android rejected transaction 13 (-1)'})

    def test_a_crash_while_removing_is_reported_with_its_location(self):
        try:
            {}['missing']
        except KeyError as error:
            detail = apps.remove_crash_detail(error)
        self.assertTrue(detail.startswith("KeyError: 'missing' at "))
        self.assertIn('test_android_apps.py', detail)
        self.assertLessEqual(len(detail), 120)

    def test_the_removal_alarm_becomes_a_reported_failure(self):
        with self.assertRaises(apps.Failure):
            apps.remove_timed_out(14, None)
        self.assertIn('signal.signal(signal.SIGALRM, remove_timed_out)', SOURCE.read_text())

    def test_only_allowed_links_are_accepted(self):
        for good, token in (('https://example.com/a?b=c', 'https'), ('http://example.com', 'http'), ('mailto:a@example.com', 'mailto'),
                            ('tel:+15551234', 'tel'), ('sms:+15551234', 'sms'), ('smsto:+15551234', 'sms'), ('HTTPS://EXAMPLE.COM', 'https')):
            self.assertEqual(apps.link_token(good), token, good)
        for bad in ('', 'file:///etc/passwd', 'content://x/y', 'intent://x#Intent;end', 'javascript:alert(1)', 'https://a b',
                    'https://a\nb', 'https://a\x00b', 'https://' + 'a' * 3000, 'example.com', None, 5, 'market://details?id=a.b'):
            self.assertIsNone(apps.link_token(bad), bad)

    def test_view_target_names_the_package_and_encodes_the_link(self):
        target = apps.view_target('org.mozilla.firefox', 'https://example.com/?a=b&c=d#frag')
        self.assertEqual(target, 'openwave-view://org.mozilla.firefox/?u=https%3A%2F%2Fexample.com%2F%3Fa%3Db%26c%3Dd%23frag')

    def test_icons_are_bounded_pngs_and_never_followed_symlinks(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, 'a.good.png').write_bytes(png(48, 48))
            Path(directory, 'a.huge.png').write_bytes(png(1024, 8))
            Path(directory, 'a.fake.png').write_bytes(b'GIF89a' + b'\0' * 64)
            Path(directory, 'a.link.png').symlink_to(Path(directory, 'a.good.png'))
            self.assertEqual(apps.png_dimensions(apps.read_icon('a.good', directory)), (48, 48))
            for package in ('a.huge', 'a.fake', 'a.link', 'a.missing'):
                with self.subTest(package=package):
                    self.assertEqual(apps.read_icon(package, directory), b'')
            result = apps.catalogue([entry('a.good')], icon_reader=lambda p: apps.read_icon(p, directory))
            self.assertEqual(base64.b64decode(result[0]['icon'])[:8], b'\x89PNG\r\n\x1a\n')

    def test_operations_and_arguments_are_fixed(self):
        text = SOURCE.read_text()
        self.assertTrue(text.startswith('#!/usr/bin/python3.14 -I\n'))
        for forbidden in ('subprocess', 'os.system', 'os.environ', 'getenv', 'shell=True', 'eval(', 'exec('):
            self.assertNotIn(forbidden, text)
        self.assertIn("if argv == ['list']:", text)
        self.assertIn("argv[0] == 'launch' and valid_package(argv[1]) and argv[1] not in HIDDEN", text)
        self.assertIn("SERVICE = 'waydroidplatform'", text)
        self.assertIn('signal.alarm(TIME_LIMIT)', text)

    def test_hidden_packages_cannot_be_launched(self):
        self.assertIn('com.android.launcher3', apps.HIDDEN)
        if apps.os.geteuid():
            self.assertEqual(apps.main(['launch', 'com.android.deskclock']), 126)


class PatientIconTests(unittest.TestCase):
    def reader_with(self, appears_after, wait=1.5, step=0.1):
        now = [0.0]
        calls = []

        def clock():
            return now[0]

        def sleep(seconds):
            now[0] += seconds

        def reader(package):
            calls.append(package)
            return b'png' if now[0] >= appears_after else b''

        return apps.patient_icon_reader(wait, step, reader, sleep, clock), calls, now

    def test_an_icon_that_appears_during_the_wait_is_returned(self):
        read, calls, _ = self.reader_with(0.35)
        self.assertEqual(read('com.example.app'), b'png')
        self.assertGreater(len(calls), 1)

    def test_an_icon_that_never_appears_stops_waiting_at_the_deadline(self):
        read, _, now = self.reader_with(10.0)
        self.assertEqual(read('com.example.app'), b'')
        self.assertLessEqual(now[0], 1.6)

    def test_the_wait_budget_is_shared_between_packages(self):
        read, _, now = self.reader_with(10.0)
        read('com.example.one')
        spent = now[0]
        read('com.example.two')
        self.assertEqual(now[0], spent)

    def test_an_icon_already_present_costs_nothing(self):
        read, calls, now = self.reader_with(0.0)
        self.assertEqual(read('com.example.app'), b'png')
        self.assertEqual((len(calls), now[0]), (1, 0.0))


class RemoveIntentTests(unittest.TestCase):
    def test_remove_shows_androids_own_uninstall_question_on_screen(self):
        calls = []

        platform = apps.Platform.__new__(apps.Platform)
        platform.screen = lambda action, data='': calls.append((action, data))
        apps.Platform.remove(platform, 'org.mozilla.firefox')
        self.assertEqual(calls, [('android.intent.action.DELETE', 'package:org.mozilla.firefox')])


class WindowModeTests(unittest.TestCase):
    def platform(self, multi):
        platform = object.__new__(apps.Platform)
        platform.sent = []
        platform.multi_window = lambda: multi

        def call(code, *strings, integer=None, trailing_integer=None):
            platform.sent.append((code,) + strings)

            class Reader:
                def read_string16(self):
                    return ''
            return Reader()
        platform.call = call
        return platform

    def test_single_window_launch_keeps_the_full_ui(self):
        platform = self.platform(False)
        platform.launch('org.lineageos.recorder')
        self.assertIn((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'Waydroid'), platform.sent)
        self.assertIn((apps.TRANSACTION_SETTINGS_PUT_STRING, 'policy_control', 'immersive.status=*'), platform.sent)
        self.assertIn((apps.TRANSACTION_LAUNCH_APP, 'org.lineageos.recorder'), platform.sent)

    def test_multi_window_launch_names_the_application_like_upstream(self):
        platform = self.platform(True)
        platform.launch('org.lineageos.recorder')
        self.assertIn((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'org.lineageos.recorder'), platform.sent)
        self.assertNotIn((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'Waydroid'), platform.sent)
        self.assertIn((apps.TRANSACTION_SETTINGS_PUT_STRING, 'policy_control', 'immersive.full=*'), platform.sent)

    def test_multi_window_view_names_the_application_after_the_intent(self):
        platform = self.platform(True)
        platform.view('org.mozilla.firefox', 'https://example.com/')
        codes = [entry[0] for entry in platform.sent]
        self.assertLess(codes.index(apps.TRANSACTION_LAUNCH_INTENT),
                        platform.sent.index((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'org.mozilla.firefox')))
        self.assertNotIn((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'Waydroid'), platform.sent)

    def test_view_asks_openland_to_open_the_link_in_the_chosen_app(self):
        platform = self.platform(False)
        platform.view('org.mozilla.firefox', 'https://example.com/')
        self.assertIn((apps.TRANSACTION_LAUNCH_INTENT, 'com.openwave.openland.action.OPEN',
                       apps.view_target('org.mozilla.firefox', 'https://example.com/')), platform.sent)
        self.assertIn('com.openwave.openland', apps.HIDDEN)

    def test_app_info_screen_opens_android_settings_for_one_package(self):
        platform = self.platform(True)
        platform.screen(apps.APP_INFO_ACTION, 'package:org.mozilla.firefox')
        self.assertIn((apps.TRANSACTION_LAUNCH_INTENT, 'android.settings.APPLICATION_DETAILS_SETTINGS',
                       'package:org.mozilla.firefox'), platform.sent)
        self.assertIn((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'com.android.settings'), platform.sent)

    def test_settings_screen_uses_the_full_window_when_not_multi_window(self):
        platform = self.platform(False)
        platform.screen(apps.SETTINGS_ACTION)
        self.assertIn((apps.TRANSACTION_SETPROP, 'waydroid.active_apps', 'Waydroid'), platform.sent)
        self.assertIn((apps.TRANSACTION_LAUNCH_INTENT, 'android.settings.SETTINGS', ''), platform.sent)


class Reader:
    def __init__(self, *values):
        self.values = list(values)

    def read_object(self):
        return self.values.pop(0) if self.values else None

    def read_int32(self):
        return (True, self.values.pop(0)) if self.values else (False, 0)


class ImeTests(unittest.TestCase):
    OWNER = 10060

    def bridge(self):
        sent, events = [], []
        bridge = apps.ImeBridge(lambda: self.OWNER, lambda remote, lost: lambda code, args: sent.append((code, args)),
                                events.append)
        return bridge, sent, events

    def test_only_openland_may_attach_and_receive_text(self):
        bridge, sent, events = self.bridge()
        self.assertFalse(bridge.request(10123, apps.IME_ATTACH, Reader(object())))
        self.assertIsNone(bridge.client)
        self.assertFalse(bridge.command(b'{"cmd":"commit","text":"secret"}'))
        self.assertTrue(bridge.request(self.OWNER, apps.IME_ATTACH, Reader(object())))
        self.assertFalse(bridge.request(10123, apps.IME_STATE, Reader(1, 0, 0)))
        self.assertEqual((sent, events), ([], []))

    def test_state_is_reported_and_a_lost_client_hides_the_keyboard(self):
        bridge, _, events = self.bridge()
        bridge.request(self.OWNER, apps.IME_ATTACH, Reader(object()))
        self.assertTrue(bridge.request(self.OWNER, apps.IME_STATE, Reader(0, 0, 0)))
        self.assertEqual(events, [])
        self.assertTrue(bridge.request(self.OWNER, apps.IME_STATE, Reader(1, 1, 0)))
        bridge.lost()
        self.assertEqual(events, [{'event': 'ime', 'shown': True, 'numeric': True, 'secret': False},
                                  {'event': 'ime', 'shown': False, 'numeric': False, 'secret': False}])
        self.assertFalse(bridge.command(b'{"cmd":"hide"}'))

    def test_commands_are_checked_before_they_reach_android(self):
        bridge, sent, _ = self.bridge()
        bridge.request(self.OWNER, apps.IME_ATTACH, Reader(object()))
        for line in (b'{"cmd":"commit","text":"\\u011f\\u00fc"}', b'{"cmd":"preedit","text":""}',
                     b'{"cmd":"delete","before":1,"after":0}', b'{"cmd":"key","key":"enter"}',
                     b'{"cmd":"cover","permille":420}', b'{"cmd":"hide"}'):
            self.assertTrue(bridge.command(line), line)
        self.assertEqual(sent, [
            (apps.IME_COMMIT, [('string16', '\u011f\u00fc')]), (apps.IME_PREEDIT, [('string16', '')]),
            (apps.IME_DELETE, [('int32', 1), ('int32', 0)]), (apps.IME_KEY, [('int32', 66)]),
            (apps.IME_COVER, [('int32', 420)]), (apps.IME_HIDE, [])])
        for line in (b'', b'[]', b'{"cmd":"commit","text":""}', b'{"cmd":"commit","text":5}',
                     b'{"cmd":"key","key":"power"}', b'{"cmd":"cover","permille":1000}',
                     b'{"cmd":"delete","before":-1,"after":0}', b'{"cmd":"cover","permille":true}',
                     b'{"cmd":"commit","text":"' + b'a' * 4001 + b'"}'):
            self.assertIsNone(apps.ime_command(line), line[:60])


if __name__ == '__main__':
    unittest.main()


class ImeLoopTests(unittest.TestCase):
    def test_the_keyboard_loop_reads_appd_without_a_glib_main_loop(self):
        registered, seen = [], []

        class Context:
            def pending(self):
                return False

        class Manager:
            def is_present(self):
                return True

            def new_local_object(self, interfaces, handler):
                return object()

            def add_service_sync(self, name, local):
                registered.append(name)
                return 0

            def add_presence_handler(self, handler):
                return 1

            def remove_handler(self, handle):
                seen.append('removed')

        gbinder = types.SimpleNamespace(ServiceManager=lambda *arguments: Manager())
        glib = types.SimpleNamespace(MainContext=types.SimpleNamespace(default=Context))
        repository = types.SimpleNamespace(GLib=glib)
        read, write = os.pipe()
        os.write(write, b'{"cmd":"hide"}\n')
        os.close(write)
        with os.fdopen(read, 'rb') as source, \
                mock.patch.dict(sys.modules, {'gbinder': gbinder, 'gi': types.SimpleNamespace(repository=repository),
                                              'gi.repository': repository}), \
                mock.patch.object(apps, 'binder_device', lambda: ('/dev/binder', 'aidl3', 'aidl3')), \
                mock.patch.object(apps.sys, 'stdin', source), \
                mock.patch.object(apps.ImeBridge, 'command', lambda bridge, line: seen.append(line)):
            self.assertEqual(apps.ime(), 0)
        self.assertEqual(registered, [apps.IME_SERVICE])
        self.assertEqual(seen, [b'{"cmd":"hide"}', 'removed'])


class UserMonitorTests(unittest.TestCase):
    def test_unlocked_and_package_events(self):
        self.assertEqual(apps.monitor_event(1), {'event': 'unlocked'})
        self.assertEqual(apps.monitor_event(2, 0, 'com.example.app'),
                         {'event': 'package', 'change': 'added', 'package': 'com.example.app'})
        self.assertEqual(apps.monitor_event(2, 1, 'com.example.app')['change'], 'removed')

    def test_untrusted_events_are_dropped(self):
        for mode, package in ((7, 'com.example.app'), (0, 'not a package'), (0, 'com.example.app\n'),
                              (0, None), (0, 'a' * 200 + '.b')):
            self.assertIsNone(apps.monitor_event(2, mode, package))
        self.assertIsNone(apps.monitor_event(99))

    def test_both_interface_names(self):
        self.assertEqual(set(apps.USER_MONITOR_INTERFACES),
                         {'id.waydro.waydroid.IUserMonitor', 'lineageos.waydroid.IUserMonitor'})

    def test_emit_is_one_json_line(self):
        import io
        stream = io.StringIO()
        apps.emit({'event': 'unlocked'}, stream)
        self.assertEqual(stream.getvalue(), '{"event":"unlocked"}\n')


class CloseTests(unittest.TestCase):
    def recorder(self):
        calls = []

        class Recorder:
            def announce(self): calls.append('announce')
            def force_stop(self, package): calls.append(('force_stop', package))
            def remove_recent(self): calls.append('remove_recent')

        return calls, Recorder()

    def test_close_one_stops_that_package_after_announcing_it(self):
        calls, fake = self.recorder()
        apps.close_one(fake, fake, 'com.android.calculator2')
        self.assertEqual(calls, ['announce', ('force_stop', 'com.android.calculator2')])

    def test_close_all_clears_androids_recent_tasks(self):
        calls, fake = self.recorder()
        apps.close_all(fake, fake)
        self.assertEqual(calls, ['announce', 'remove_recent'])


class BinderServiceTests(unittest.TestCase):
    class Reader:
        def __init__(self, numbers):
            self.numbers = iter(numbers)

        def read_int32(self):
            value = next(self.numbers, None)
            return (value is not None), value

    def service(self, cls, replies):
        sent = []
        service = cls.__new__(cls)

        def transact(code, *arguments):
            sent.append((code,) + arguments)
            return self.Reader(replies.pop(0))
        service.transact = transact
        return service, sent

    def test_force_stop_names_the_package_for_the_owner(self):
        service, sent = self.service(apps.Activities, [[0]])
        service.force_stop('org.a.one')
        self.assertEqual(sent, [(76, ('string16', 'org.a.one'), ('int32', 0))])

    def test_a_system_flag_marks_part_of_android(self):
        service, sent = self.service(apps.Packages, [[0, 10063], [0, 0x20c8bf45], [0, 10120], [0, 0x20c8bf44]])
        self.assertTrue(service.is_system('com.android.clock'))
        self.assertFalse(service.is_system('org.a.one'))
        self.assertEqual(sent[:2], [(5, ('string16', 'com.android.clock'), ('int64', 0), ('int32', 0)),
                                    (24, ('int32', 10063))])

    def test_an_unknown_package_or_a_refusal_is_a_failure(self):
        for replies in ([[0, -1]], [[-1]], [[]]):
            service, _ = self.service(apps.Packages, replies)
            with self.assertRaises(apps.Failure):
                service.is_system('org.a.one')


class IdleTests(unittest.TestCase):
    def test_each_idle_stamp_is_reported_once(self):
        self.assertEqual(apps.idle_event(0, 0), (None, 0))
        self.assertEqual(apps.idle_event(41, 0), ({'event': 'idle'}, 41))
        self.assertEqual(apps.idle_event(41, 41), (None, 41))
        self.assertEqual(apps.idle_event(0, 41), (None, 41))
        self.assertEqual(apps.idle_event(43, 41), ({'event': 'idle'}, 43))

    def test_untrusted_readings_are_ignored(self):
        for value in (-1, None, 'x', 1.5):
            self.assertEqual(apps.idle_event(value, 7), (None, 7))


class BackTests(unittest.TestCase):
    HOME = (1, apps.FALLBACK_HOME)

    def watch(self, *steps):
        watch = apps.BackWatch()
        return [watch.update(front, stamp, now) for front, stamp, now in steps]

    def test_back_to_the_empty_home_returns_once(self):
        app = (5, 'com.android.settings/com.android.settings.Settings')
        self.assertEqual(self.watch((self.HOME, 1, 0), (app, 2, 1), (app, 2, 20), (self.HOME, 2, 21),
                                    (self.HOME, 2, 22)), [False, False, False, True, False])

    def test_back_to_the_openland_home_returns_once(self):
        home = (1, apps.OPENLAND_HOME)
        app = (5, 'com.android.settings/com.android.settings.Settings')
        self.assertEqual(self.watch((home, 1, 0), (app, 2, 1), (app, 2, 20), (home, 2, 21),
                                    (home, 2, 22)), [False, False, False, True, False])

    def test_back_that_uncovers_an_older_app_returns(self):
        first, second = (5, 'org.a/org.a.Main'), (6, 'org.b/org.b.Main')
        self.assertEqual(self.watch((self.HOME, 1, 0), (first, 2, 1), (second, 3, 10), (first, 3, 30)),
                         [False, False, False, True])

    def test_switching_from_openwave_is_not_back(self):
        first, second = (5, 'org.a/org.a.Main'), (6, 'org.b/org.b.Main')
        self.assertEqual(self.watch((self.HOME, 1, 0), (first, 2, 1), (second, 3, 10), (first, 4, 30)),
                         [False, False, False, False])

    def test_back_inside_what_an_app_opened_stays_in_android(self):
        first, child = (5, 'org.a/org.a.Main'), (6, 'org.b/org.b.View')
        self.assertEqual(self.watch((self.HOME, 1, 0), (first, 2, 1), (child, 2, 20), (first, 2, 30),
                                    (self.HOME, 2, 40)), [False, False, False, False, True])

    def test_a_missing_task_keeps_the_last_one(self):
        app = (5, 'org.a/org.a.Main')
        self.assertEqual(self.watch((app, 1, 0), (None, 1, 1), (self.HOME, 1, 2)), [False, False, True])

    def test_the_front_task_is_read_from_the_reply(self):
        class Reader:
            def __init__(self, numbers, names):
                self.numbers, self.names = iter(numbers), iter(names)

            def read_int32(self):
                value = next(self.numbers, None)
                return (value is not None), value

            def read_string16(self):
                return next(self.names)

        reply = Reader([0, 1, 1, 0, 0, 720, 1600, 2, 7, 8, 2], ['org.a/org.a.Main', apps.FALLBACK_HOME])
        self.assertEqual(apps.parse_front(reply), (8, apps.FALLBACK_HOME))
        self.assertIsNone(apps.parse_front(Reader([0, 0], [])))
        with self.assertRaises(apps.Failure):
            apps.parse_front(Reader([0, 1, 1, 0], []))
        with self.assertRaises(apps.Failure):
            apps.parse_front(Reader([-1], []))


class TasksTests(unittest.TestCase):
    def test_running_packages_are_validated_and_deduplicated(self):
        event = apps.tasks_event('com.android.calculator2,com.android.deskclock,com.android.calculator2')
        self.assertEqual(event, {'event': 'tasks', 'packages': ['com.android.calculator2', 'com.android.deskclock']})

    def test_untrusted_task_text_is_dropped(self):
        self.assertEqual(apps.tasks_event('')['packages'], [])
        self.assertEqual(apps.tasks_event(None)['packages'], [])
        self.assertEqual(apps.tasks_event('not a package,../etc,com.openwave.tinh,com.example.ok\n')['packages'], [])
        self.assertEqual(apps.tasks_event('com.example.ok,' + 'x' * 5000)['packages'], [])
