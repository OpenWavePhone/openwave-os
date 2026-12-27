#!/usr/bin/python3.14 -I
import base64
from pathlib import Path
import configparser
import json
import os
import re
import select
import signal
import stat
import struct
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, '/Applications/org.openwave.androidsupport/lib/python3.14/site-packages')

SERVICE = 'waydroidplatform'
INTERFACES = ('id.waydro.waydroid.IPlatform', 'lineageos.waydroid.IPlatform')
TRANSACTION_GETPROP = 1
TRANSACTION_SETPROP = 2
TRANSACTION_GET_APPS_INFO = 3
TRANSACTION_LAUNCH_APP = 7
TRANSACTION_SETTINGS_PUT_STRING = 9
TRANSACTION_SETTINGS_PUT_INT = 11
TRANSACTION_SETTINGS_GET_STRING = 10
TRANSACTION_SETTINGS_GET_INT = 12
TRANSACTION_LAUNCH_INTENT = 13
UNINSTALL_ACTION = 'android.intent.action.DELETE'
UNINSTALLER_ACTIVITY = '.UninstallerActivity'
SETTINGS_SECURE = 1
SETTINGS_GLOBAL = 2

CONFIG = '/var/lib/waydroid/waydroid.cfg'
ICONS = '/var/lib/waydroid-user/data/icons'
PACKAGE = re.compile(r'[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+')
MAX_PACKAGE = 128 - len('org.openwave.android.')
MAX_NAME = 64
MAX_APPS = 512
MAX_ICON_BYTES = 256 * 1024
ICON_WAIT_SECONDS = 1.5
ICON_WAIT_STEP = 0.1
MAX_ICON_SIDE = 512
LAUNCHER = 'android.intent.category.LAUNCHER'
HIDDEN = frozenset({'com.android.launcher3', 'org.lineageos.setupwizard',
                    'org.lineageos.waydroidupdater', 'com.openwave.tinh', 'com.openwave.openland'})
TIME_LIMIT = 20
USER_MONITOR = 'waydroidusermonitor'
USER_MONITOR_INTERFACES = ['id.waydro.waydroid.IUserMonitor', 'lineageos.waydroid.IUserMonitor']
TRANSACTION_USER_UNLOCKED = 1
TRANSACTION_PACKAGE_STATE_CHANGED = 2
PACKAGE_MODES = {0: 'added', 1: 'removed', 2: 'updated'}
IME_SERVICE = 'openwaveime'
IME_PACKAGE = 'com.openwave.openland'
IME_HOST_INTERFACE = 'com.openwave.openland.IImeHost'
IME_CLIENT_INTERFACE = 'com.openwave.openland.IImeClient'
IME_ATTACH = 1
IME_STATE = 2
IME_COMMIT = 1
IME_PREEDIT = 2
IME_DELETE = 3
IME_KEY = 4
IME_COVER = 5
IME_HIDE = 6
IME_KEYS = {'enter': 66, 'backspace': 67, 'tab': 61, 'escape': 111, 'left': 21, 'right': 22, 'up': 19, 'down': 20,
            'delete': 112, 'home': 122, 'end': 123}
MAX_IME_TEXT = 4000
MAX_IME_LINE = 65536
IDLE_SETTING = 'openwave_android_idle'
IDLE_POLL_MS = 1000
TASKS_POLL_MS = 250
TASKS_SETTING = 'openwave_android_tasks'
TASKS_SEQ_SETTING = 'openwave_android_tasks_seq'
MAX_TASKS_TEXT = 4096
TASK_SERVICE = 'activity_task'
TASK_INTERFACE = 'android.app.IActivityTaskManager'
TASK_SDK = '33'
TRANSACTION_FOCUSED_ROOT_TASK = 31
TRANSACTION_REMOVE_RECENT_TASKS = 23
ACTIVITY_SERVICE = 'activity'
ACTIVITY_INTERFACE = 'android.app.IActivityManager'
TRANSACTION_FORCE_STOP = 76
PACKAGE_SERVICE = 'package'
PACKAGE_INTERFACE = 'android.content.pm.IPackageManager'
TRANSACTION_PACKAGE_UID = 5
TRANSACTION_UID_FLAGS = 24
FLAG_SYSTEM = 1
FALLBACK_HOME = 'com.android.settings/com.android.settings.FallbackHome'
OPENLAND_HOME = 'com.openwave.openland/com.openwave.openland.HomeActivity'
HOME_ACTIVITIES = frozenset({FALLBACK_HOME, OPENLAND_HOME})
LAUNCH_SEQ_SETTING = 'openwave_android_launch_seq'
LAUNCH_SECONDS = 5
FRONT_POLL_MS = 150
LOOP_TICK_SECONDS = 0.1
HANDLERS_SETTING = 'openwave_android_handlers'
HANDLERS_SEQ_SETTING = 'openwave_android_handlers_seq'
EXIT_CANCELLED = 4
MAX_HANDLERS_TEXT = 65536
HANDLER_TOKENS = frozenset({'http', 'https', 'mailto', 'tel', 'sms'})
VIEW_ACTION = 'com.openwave.openland.action.OPEN'
SETTINGS_PACKAGE = 'com.android.settings'
SETTINGS_ACTION = 'android.settings.SETTINGS'
APP_INFO_ACTION = 'android.settings.APPLICATION_DETAILS_SETTINGS'
VIEW_SCHEME = 'openwave-view'
MAX_LINK = 2048
REMOVE_WAIT_SECONDS = 110
REMOVE_LIMIT = 125
REMOVE_SETTLE_SECONDS = 4
REMOVE_ASK_SECONDS = 15
REMOVE_POLL_SECONDS = 0.5
LINK = re.compile(r'[A-Za-z][A-Za-z0-9+.-]{0,31}:[\x21-\x7e]{1,2040}')


class Failure(Exception):
    pass


def valid_package(value):
    return isinstance(value, str) and len(value) <= MAX_PACKAGE and bool(PACKAGE.fullmatch(value))


def clean_name(value):
    if not isinstance(value, str):
        return ''
    value = ''.join(ch for ch in value if ch.isprintable()).strip()
    return value[:MAX_NAME]


def png_dimensions(data):
    if len(data) < 33 or data[:8] != b'\x89PNG\r\n\x1a\n' or data[12:16] != b'IHDR':
        return None
    width, height = struct.unpack('>II', data[16:24])
    return (width, height) if width and height else None


def read_icon(package, directory=ICONS):
    try:
        fd = os.open(os.path.join(directory, package + '.png'),
                     os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
    except OSError:
        return b''
    try:
        st = os.fstat(fd)
        if not stat.S_ISREG(st.st_mode) or not 0 < st.st_size <= MAX_ICON_BYTES:
            return b''
        data = os.read(fd, MAX_ICON_BYTES + 1)
    finally:
        os.close(fd)
    size = png_dimensions(data)
    if len(data) > MAX_ICON_BYTES or not size or max(size) > MAX_ICON_SIDE:
        return b''
    return data


def patient_icon_reader(wait=ICON_WAIT_SECONDS, step=ICON_WAIT_STEP, reader=read_icon,
                        sleep=time.sleep, clock=time.monotonic):
    deadline = clock() + wait

    def read(package):
        while True:
            data = reader(package)
            if data or clock() >= deadline:
                return data
            sleep(step)
    return read


def parse_handlers(text):
    result = {}
    if not isinstance(text, str) or len(text) > MAX_HANDLERS_TEXT:
        return result
    for entry in text.split(';')[:MAX_APPS]:
        package, _, tokens = entry.partition('=')
        if not valid_package(package) or package in HIDDEN:
            continue
        kept = sorted({token for token in tokens.split(',') if token in HANDLER_TOKENS})
        if kept:
            result[package] = kept
    return result


def removable_packages(packages, names):
    return {name for name in names
            if valid_package(name) and name not in HIDDEN and not packages.is_system(name)}


def remove_package(platform, tasks, package, sleep=time.sleep, clock=time.monotonic):
    try:
        platform.remove(package)
    except Failure as error:
        return {'removed': False, 'detail': str(error)[:120]}
    start = clock()
    asked, left = False, None
    while True:
        if package not in {app.get('packageName') for app in platform.apps()}:
            return {'removed': True}
        try:
            front = tasks.front()
        except Failure:
            front = None
        now = clock()
        if front is not None:
            if str(front[1]).endswith(UNINSTALLER_ACTIVITY):
                asked, left = True, None
            elif asked and left is None:
                left = now
        if left is not None and now - left >= REMOVE_SETTLE_SECONDS:
            return {'removed': False, 'cancelled': True}
        if not asked and now - start >= REMOVE_ASK_SECONDS:
            return {'removed': False, 'detail': 'Android did not ask for confirmation'}
        if now - start >= REMOVE_WAIT_SECONDS:
            return {'removed': False, 'detail': 'Android did not answer in time'}
        sleep(REMOVE_POLL_SECONDS)


def remove_timed_out(signum, frame):
    raise Failure('the removal helper ran out of time')


def remove_crash_detail(error):
    import traceback
    frames = traceback.extract_tb(error.__traceback__)[-2:]
    where = ' <- '.join(f'{Path(frame.filename).name}:{frame.lineno}:{frame.name}' for frame in reversed(frames))
    return f'{type(error).__name__}: {error} at {where}'[:120]


def link_token(url):
    if not isinstance(url, str) or len(url) > MAX_LINK or not LINK.fullmatch(url):
        return None
    scheme = url.split(':', 1)[0].lower()
    if scheme == 'smsto':
        scheme = 'sms'
    return scheme if scheme in HANDLER_TOKENS else None


def immersive_policy(multi):
    return 'immersive.full=*' if multi else 'immersive.status=*'


def view_target(package, url):
    from urllib.parse import quote
    return f'{VIEW_SCHEME}://{package}/?u={quote(url, safe="")}'


def catalogue(apps, icon_reader=read_icon, handlers=None, removable=None):
    entries = {}
    for app in apps[:MAX_APPS]:
        package = app.get('packageName')
        if not valid_package(package) or package in HIDDEN or package in entries:
            continue
        if LAUNCHER not in app.get('categories', ()):
            continue
        name = clean_name(app.get('name')) or package
        icon = icon_reader(package)
        entries[package] = {'package': package, 'name': name,
                            'icon': base64.b64encode(icon).decode() if icon else ''}
        if handlers and handlers.get(package):
            entries[package]['schemes'] = list(handlers[package])
        if removable and package in removable:
            entries[package]['removable'] = True
    return [entries[key] for key in sorted(entries)]


def monitor_event(code, mode=None, package=None):
    if code == TRANSACTION_USER_UNLOCKED:
        return {'event': 'unlocked'}
    if code == TRANSACTION_PACKAGE_STATE_CHANGED and mode in PACKAGE_MODES and valid_package(package):
        return {'event': 'package', 'change': PACKAGE_MODES[mode], 'package': package}
    return None


def tasks_event(text):
    packages = []
    if isinstance(text, str) and len(text) <= MAX_TASKS_TEXT:
        for name in text.split(','):
            if valid_package(name) and name not in HIDDEN and name not in packages:
                packages.append(name)
    return {'event': 'tasks', 'packages': packages[:MAX_APPS]}


def idle_event(value, reported):
    if not isinstance(value, int) or value <= 0 or value == reported:
        return None, reported
    return {'event': 'idle'}, value


def parse_front(reader):
    def number():
        ok, value = reader.read_int32()
        if not ok:
            raise Failure('Android sent a short task reply')
        return value

    if number():
        raise Failure('Android rejected the task query')
    if number() != 1:
        return None
    if number() == 1:
        for _ in range(4):
            number()
    count = number()
    if not 0 < count <= MAX_APPS:
        return None
    tasks = [number() for _ in range(count)]
    if number() != count:
        raise Failure('Android sent an unexpected task reply')
    names = [reader.read_string16() for _ in range(count)]
    return tasks[-1], names[-1]


class BackWatch:
    def __init__(self):
        self.task = None
        self.at_home = False
        self.newest = 0
        self.parents = {}
        self.stamp = None
        self.deadline = 0

    def update(self, front, stamp, now):
        if stamp != self.stamp:
            if self.stamp is not None:
                self.deadline = now + LAUNCH_SECONDS
            self.stamp = stamp
        if front is None or front[0] == self.task:
            return False
        task, name = front
        launched = now < self.deadline
        self.deadline = 0
        previous, was_home = self.task, self.at_home
        self.task, self.at_home = task, name in HOME_ACTIVITIES
        new = task > self.newest
        self.newest = max(self.newest, task)
        if launched:
            self.parents.pop(task, None)
        elif new and previous is not None and not was_home:
            self.parents[task] = previous
        if previous is None or was_home:
            return False
        if self.at_home:
            return True
        if launched or new:
            return False
        return self.parents.get(previous) != task


def emit(event, stream=None):
    stream = stream or sys.stdout
    stream.write(json.dumps(event, separators=(',', ':')) + '\n')
    stream.flush()


def binder_device():
    config = configparser.ConfigParser()
    if not config.read(CONFIG) or not config.has_section('waydroid'):
        raise Failure('Waydroid is not initialized')
    section = config['waydroid']
    driver = section.get('binder', '')
    if not re.fullmatch(r'[a-z][a-z0-9-]{0,31}', driver):
        raise Failure('unexpected Binder driver name')
    path = '/dev/' + driver
    if not stat.S_ISCHR(os.stat(path).st_mode):
        raise Failure('Binder device is not a character device')
    return path, section.get('service_manager_protocol', ''), section.get('binder_protocol', '')


class AndroidService:
    def __init__(self, platform, name, interface):
        import gbinder
        if platform.getprop('ro.build.version.sdk') != TASK_SDK:
            raise Failure('this Android version is not supported')
        path, manager_protocol, binder_protocol = binder_device()
        try:
            manager = gbinder.ServiceManager(path, manager_protocol, binder_protocol)
        except TypeError:
            manager = gbinder.ServiceManager(path)
        remote, _ = manager.get_service_sync(name)
        if not remote:
            raise Failure(f'Android {name} service is unavailable')
        self.client = gbinder.Client(remote, interface)

    def transact(self, code, *arguments):
        request = self.client.new_request()
        for kind, value in arguments:
            getattr(request, 'append_' + kind)(value)
        reply, status = self.client.transact_sync_reply(code, request)
        if status:
            raise Failure(f'Binder transaction {code} failed ({status})')
        return reply.init_reader()

    def call(self, code, *arguments):
        reader = self.transact(code, *arguments)
        ok, exception = reader.read_int32()
        if not ok or exception:
            raise Failure(f'Android rejected transaction {code} ({exception})')
        return reader

    def number(self, code, *arguments):
        ok, value = self.call(code, *arguments).read_int32()
        if not ok:
            raise Failure(f'Android sent a short reply to transaction {code}')
        return value


class Tasks(AndroidService):
    def __init__(self, platform):
        super().__init__(platform, TASK_SERVICE, TASK_INTERFACE)

    def front(self):
        return parse_front(self.transact(TRANSACTION_FOCUSED_ROOT_TASK))

    def remove_recent(self):
        self.call(TRANSACTION_REMOVE_RECENT_TASKS)


class Activities(AndroidService):
    def __init__(self, platform):
        super().__init__(platform, ACTIVITY_SERVICE, ACTIVITY_INTERFACE)

    def force_stop(self, package):
        self.call(TRANSACTION_FORCE_STOP, ('string16', package), ('int32', 0))


class Packages(AndroidService):
    def __init__(self, platform):
        super().__init__(platform, PACKAGE_SERVICE, PACKAGE_INTERFACE)

    def uid(self, package):
        uid = self.number(TRANSACTION_PACKAGE_UID, ('string16', package), ('int64', 0), ('int32', 0))
        if uid < 0:
            raise Failure(f'Android does not know {package}')
        return uid

    def is_system(self, package):
        return bool(self.number(TRANSACTION_UID_FLAGS, ('int32', self.uid(package))) & FLAG_SYSTEM)


class Platform:
    def __init__(self):
        import gbinder
        path, manager_protocol, binder_protocol = binder_device()
        try:
            manager = gbinder.ServiceManager(path, manager_protocol, binder_protocol)
        except TypeError:
            manager = gbinder.ServiceManager(path)
        if not manager.is_present():
            raise Failure('Android service manager is not running')
        remote, _ = manager.get_service_sync(SERVICE)
        if not remote:
            raise Failure('Android platform service is unavailable')
        for interface in INTERFACES:
            self.client = gbinder.Client(remote, interface)
            try:
                self.getprop('ro.build.version.sdk')
                return
            except Failure:
                continue
        raise Failure('Android platform service rejected every known interface')

    def transact(self, code, *strings, integer=None, trailing_integer=None):
        request = self.client.new_request()
        if integer is not None:
            request.append_int32(integer)
        for value in strings:
            request.append_string16(value)
        if trailing_integer is not None:
            request.append_int32(trailing_integer)
        reply, status = self.client.transact_sync_reply(code, request)
        if status:
            raise Failure(f'Binder transaction {code} failed ({status})')
        reader = reply.init_reader()
        _, exception = reader.read_int32()
        if exception:
            raise Failure(f'Android rejected transaction {code} ({exception})')
        return reply, reader

    def call(self, code, *strings, integer=None, trailing_integer=None):
        return self.transact(code, *strings, integer=integer, trailing_integer=trailing_integer)[1]

    def getprop(self, name):
        return self.call(TRANSACTION_GETPROP, name, '').read_string16()

    def multi_window(self):
        try:
            return self.getprop('persist.waydroid.multi_windows') == 'true'
        except Failure:
            return False

    def apps(self):
        reader = self.call(TRANSACTION_GET_APPS_INFO)
        _, count = reader.read_int32()
        apps = []
        for _ in range(min(max(count, 0), MAX_APPS)):
            _, present = reader.read_int32()
            if present != 1:
                continue
            app = {key: reader.read_string16() for key in (
                'name', 'packageName', 'action', 'launchIntent',
                'componentPackageName', 'componentClassName')}
            _, categories = reader.read_int32()
            app['categories'] = [reader.read_string16() for _ in range(min(max(categories, 0), 32))]
            apps.append(app)
        return apps

    def handlers(self):
        _, stamp = self.call(TRANSACTION_SETTINGS_GET_INT, HANDLERS_SEQ_SETTING,
                             integer=SETTINGS_GLOBAL).read_int32()
        if not isinstance(stamp, int) or stamp <= 0:
            return {}
        text = self.call(TRANSACTION_SETTINGS_GET_STRING, HANDLERS_SETTING,
                         integer=SETTINGS_GLOBAL).read_string16()
        return parse_handlers(text)

    def remove(self, package):
        self.screen(UNINSTALL_ACTION, 'package:' + package)

    def prepare(self, window='Waydroid'):
        if window:
            self.call(TRANSACTION_SETPROP, 'waydroid.active_apps', window)
        self.call(TRANSACTION_SETTINGS_PUT_INT, 'device_provisioned', integer=SETTINGS_GLOBAL, trailing_integer=1)
        self.call(TRANSACTION_SETTINGS_PUT_INT, 'user_setup_complete', integer=SETTINGS_SECURE, trailing_integer=1)

    def announce(self):
        self.call(TRANSACTION_SETTINGS_PUT_INT, LAUNCH_SEQ_SETTING, integer=SETTINGS_GLOBAL,
                  trailing_integer=time.monotonic_ns() // 1000000 % 2147483647 or 1)

    def view(self, package, url):
        multi = self.multi_window()
        self.prepare(None if multi else 'Waydroid')
        self.announce()
        self.call(TRANSACTION_LAUNCH_INTENT, VIEW_ACTION, view_target(package, url))
        if multi:
            self.call(TRANSACTION_SETPROP, 'waydroid.active_apps', package)
        self.call(TRANSACTION_SETTINGS_PUT_STRING, 'policy_control', immersive_policy(multi),
                  integer=SETTINGS_GLOBAL)

    def screen(self, action, data=''):
        multi = self.multi_window()
        self.prepare(None if multi else 'Waydroid')
        self.announce()
        self.call(TRANSACTION_LAUNCH_INTENT, action, data)
        if multi:
            self.call(TRANSACTION_SETPROP, 'waydroid.active_apps', SETTINGS_PACKAGE)
        self.call(TRANSACTION_SETTINGS_PUT_STRING, 'policy_control', immersive_policy(multi),
                  integer=SETTINGS_GLOBAL)

    def launch(self, package):
        multi = self.multi_window()
        self.call(TRANSACTION_SETPROP, 'waydroid.active_apps', package if multi else 'Waydroid')
        self.call(TRANSACTION_SETTINGS_PUT_INT, 'device_provisioned', integer=SETTINGS_GLOBAL, trailing_integer=1)
        self.call(TRANSACTION_SETTINGS_PUT_INT, 'user_setup_complete', integer=SETTINGS_SECURE, trailing_integer=1)
        self.announce()
        self.call(TRANSACTION_LAUNCH_APP, package)
        self.call(TRANSACTION_SETTINGS_PUT_STRING, 'policy_control', immersive_policy(multi),
                  integer=SETTINGS_GLOBAL)


def watch():
    import gbinder
    from gi.repository import GLib
    path, manager_protocol, binder_protocol = binder_device()
    try:
        manager = gbinder.ServiceManager(path, manager_protocol, binder_protocol)
    except TypeError:
        manager = gbinder.ServiceManager(path)
    context = GLib.MainContext.default()
    outcome = {'status': 1, 'running': True}

    def stop():
        outcome['running'] = False
        context.wakeup()

    def handler(request, code, flags):
        reader = request.init_reader()
        reply = local.new_reply()
        if code == TRANSACTION_USER_UNLOCKED:
            event = monitor_event(code)
        elif code == TRANSACTION_PACKAGE_STATE_CHANGED:
            _, mode = reader.read_int32()
            package = reader.read_string16()
            event = monitor_event(code, mode, package)
        else:
            return reply, -99999
        try:
            if event:
                emit(event)
        except (BrokenPipeError, OSError):
            stop()
        reply.append_int32(0)
        return reply, 0

    local = manager.new_local_object(USER_MONITOR_INTERFACES, handler)

    def presence():
        if not manager.is_present():
            outcome['status'] = 0
            stop()
            return
        status = manager.add_service_sync(USER_MONITOR, local)
        if status:
            emit({'event': 'error', 'message': f'cannot register {USER_MONITOR} ({status})'})
            stop()
            return
        emit({'event': 'registered'})

    state = {'platform': None, 'reported': None}

    def poll_tasks():
        try:
            if state['platform'] is None:
                state['platform'] = Platform()
            _, stamp = state['platform'].call(TRANSACTION_SETTINGS_GET_INT, TASKS_SEQ_SETTING,
                                              integer=SETTINGS_GLOBAL).read_int32()
            if isinstance(stamp, int) and stamp > 0 and stamp != state.get('tasks'):
                text = state['platform'].call(TRANSACTION_SETTINGS_GET_STRING, TASKS_SETTING,
                                              integer=SETTINGS_GLOBAL).read_string16()
                state['tasks'] = stamp
                emit(tasks_event(text))
        except (BrokenPipeError, OSError):
            stop()
        except Exception:
            state['platform'] = None

    def poll_idle():
        try:
            if state['platform'] is None:
                state['platform'] = Platform()
            _, value = state['platform'].call(TRANSACTION_SETTINGS_GET_INT, IDLE_SETTING,
                                              integer=SETTINGS_GLOBAL).read_int32()
        except Exception as error:
            state['platform'] = None
            if not state.get('warned'):
                state['warned'] = True
                try:
                    emit({'event': 'note', 'message': f'idle reading failed: {type(error).__name__}: {error}'[:200]})
                except (BrokenPipeError, OSError):
                    stop()
            return
        try:
            _, handler_stamp = state['platform'].call(TRANSACTION_SETTINGS_GET_INT, HANDLERS_SEQ_SETTING,
                                                      integer=SETTINGS_GLOBAL).read_int32()
            if isinstance(handler_stamp, int) and handler_stamp > 0 and handler_stamp != state.get('handlers'):
                first = state.get('handlers') is None
                state['handlers'] = handler_stamp
                if not first:
                    emit({'event': 'handlers'})
        except (BrokenPipeError, OSError):
            stop()
            return
        except Exception:
            state['platform'] = None
            return
        if state['reported'] is None:
            state['reported'] = value if isinstance(value, int) else 0
            return
        event, state['reported'] = idle_event(value, state['reported'])
        try:
            if event:
                emit(event)
        except (BrokenPipeError, OSError):
            stop()

    back = {'tasks': None, 'watch': BackWatch()}

    def poll_front():
        try:
            if state['platform'] is None:
                state['platform'] = Platform()
            if back['tasks'] is None:
                if state['platform'].getprop('ro.build.version.sdk') != TASK_SDK:
                    return
                back['tasks'] = Tasks(state['platform'])
                back['watch'] = BackWatch()
            front = back['tasks'].front()
            _, stamp = state['platform'].call(TRANSACTION_SETTINGS_GET_INT, LAUNCH_SEQ_SETTING,
                                              integer=SETTINGS_GLOBAL).read_int32()
            if back['watch'].update(front, stamp, time.monotonic()) and not state['platform'].multi_window():
                emit({'event': 'back_home'})
        except (BrokenPipeError, OSError):
            stop()
        except Exception as error:
            state['platform'] = None
            back['tasks'] = None
            if not back.get('warned'):
                back['warned'] = True
                try:
                    emit({'event': 'note', 'message': f'front reading failed: {type(error).__name__}: {error}'[:200]})
                except (BrokenPipeError, OSError):
                    stop()

    if not manager.is_present():
        raise Failure('Android service manager is not running')
    presence()
    handle = manager.add_presence_handler(presence)
    next_poll = time.monotonic() + IDLE_POLL_MS / 1000
    next_tasks = time.monotonic()
    next_front = time.monotonic()
    while outcome['running']:
        while context.pending():
            context.iteration(False)
        if time.monotonic() >= next_tasks:
            poll_tasks()
            next_tasks = time.monotonic() + TASKS_POLL_MS / 1000
        if outcome['running'] and time.monotonic() >= next_front:
            poll_front()
            next_front = time.monotonic() + FRONT_POLL_MS / 1000
        if outcome['running'] and time.monotonic() >= next_poll:
            poll_idle()
            next_poll = time.monotonic() + IDLE_POLL_MS / 1000
        time.sleep(LOOP_TICK_SECONDS)
    manager.remove_handler(handle)
    return outcome['status']


def ime_command(line):
    try:
        message = json.loads(line)
        name = message['cmd']
        if name in ('commit', 'preedit'):
            text = message['text']
            if not isinstance(text, str) or len(text) > MAX_IME_TEXT or (name == 'commit' and not text):
                return None
            return (IME_COMMIT if name == 'commit' else IME_PREEDIT), [('string16', text)]
        if name == 'delete':
            before, after = message['before'], message['after']
            if not all(type(value) is int and 0 <= value <= MAX_IME_TEXT for value in (before, after)):
                return None
            return IME_DELETE, [('int32', before), ('int32', after)]
        if name == 'key':
            return IME_KEY, [('int32', IME_KEYS[message['key']])]
        if name == 'cover':
            permille = message['permille']
            if type(permille) is not int or not 0 < permille < 1000:
                return None
            return IME_COVER, [('int32', permille)]
        if name == 'hide':
            return IME_HIDE, []
    except (KeyError, TypeError, ValueError):
        return None
    return None


class ImeBridge:
    def __init__(self, owner, connect, report):
        self.owner = owner
        self.connect = connect
        self.report = report
        self.client = None
        self.shown = False

    def request(self, sender, code, reader):
        if sender != self.owner():
            return False
        if code == IME_ATTACH:
            remote = reader.read_object()
            if remote is None:
                return False
            self.client = self.connect(remote, self.lost)
            return True
        if code == IME_STATE and self.client is not None:
            values = []
            for _ in range(3):
                ok, value = reader.read_int32()
                if not ok:
                    return False
                values.append(bool(value))
            self.state(*values)
            return True
        return False

    def state(self, shown, numeric, secret):
        if not shown and not self.shown:
            return
        self.shown = shown
        self.report({'event': 'ime', 'shown': shown, 'numeric': numeric, 'secret': secret})

    def lost(self):
        self.client = None
        self.state(False, False, False)

    def command(self, line):
        parsed = ime_command(line)
        if parsed is None or self.client is None:
            return False
        self.client(*parsed)
        return True


def ime():
    import gbinder
    from gi.repository import GLib
    path, manager_protocol, binder_protocol = binder_device()
    try:
        manager = gbinder.ServiceManager(path, manager_protocol, binder_protocol)
    except TypeError:
        manager = gbinder.ServiceManager(path)
    if not manager.is_present():
        raise Failure('Android service manager is not running')
    context = GLib.MainContext.default()
    outcome = {'status': 0, 'uid': None, 'running': True}

    def stop(status):
        outcome['status'] = status
        outcome['running'] = False

    def report(event):
        try:
            emit(event)
        except (BrokenPipeError, OSError):
            stop(1)

    def owner():
        if outcome['uid'] is None:
            outcome['uid'] = Packages(Platform()).uid(IME_PACKAGE)
        return outcome['uid']

    def connect(remote, lost):
        client = gbinder.Client(remote, IME_CLIENT_INTERFACE)
        remote.add_death_handler(lost)

        def send(code, arguments, keep=remote):
            request = client.new_request()
            for kind, value in arguments:
                getattr(request, 'append_' + kind)(value)
            client.transact_sync_oneway(code, request)

        return send

    bridge = ImeBridge(owner, connect, report)

    def handler(request, code, flags):
        reply = local.new_reply()
        try:
            accepted = bridge.request(request.sender_euid(), code, request.init_reader())
        except Exception as error:
            report({'event': 'note', 'message': f'keyboard request failed: {type(error).__name__}: {error}'[:200]})
            accepted = False
        if not accepted:
            return reply, -1
        reply.append_int32(0)
        return reply, 0

    local = manager.new_local_object([IME_HOST_INTERFACE], handler)

    def presence():
        if not manager.is_present():
            stop(0)
            return
        status = manager.add_service_sync(IME_SERVICE, local)
        if status:
            report({'event': 'error', 'message': f'cannot register {IME_SERVICE} ({status})'})
            stop(1)

    presence()
    handle = manager.add_presence_handler(presence)
    pending = bytearray()
    source = sys.stdin.fileno()

    def readable():
        chunk = os.read(source, 4096)
        if not chunk:
            stop(0)
            return
        pending.extend(chunk)
        while (end := pending.find(b'\n')) >= 0:
            line = bytes(pending[:end])
            del pending[:end + 1]
            try:
                bridge.command(line)
            except Exception as error:
                report({'event': 'note', 'message': f'keyboard command failed: {type(error).__name__}'})
        if len(pending) > MAX_IME_LINE:
            pending.clear()

    while outcome['running']:
        while context.pending():
            context.iteration(False)
        if outcome['running'] and select.select([source], [], [], LOOP_TICK_SECONDS)[0]:
            readable()
    manager.remove_handler(handle)
    return outcome['status']


def close_all(platform, tasks):
    platform.announce()
    tasks.remove_recent()


def close_one(platform, activities, package):
    platform.announce()
    activities.force_stop(package)


def main(argv):
    if os.getuid() or os.geteuid():
        print('android-apps: must be started as root by appd', file=sys.stderr)
        return 126
    try:
        if argv in (['watch'], ['ime']):
            try:
                return watch() if argv == ['watch'] else ime()
            except Exception as error:
                import traceback
                where = ' <- '.join(f'{Path(frame.filename).name}:{frame.lineno}:{frame.name}'
                                    for frame in reversed(traceback.extract_tb(error.__traceback__)[-3:]))
                emit({'event': 'error', 'message': f'{type(error).__name__}: {error} at {where}'[:300]})
                return 1
        signal.alarm(TIME_LIMIT)
        if argv == ['list']:
            platform = Platform()
            apps = platform.apps()
            try:
                handlers = platform.handlers()
            except Exception:
                handlers = {}
            try:
                removable = removable_packages(Packages(platform), [app['packageName'] for app in apps])
            except Exception:
                removable = set()
            print(json.dumps({'apps': catalogue(apps, icon_reader=patient_icon_reader(), handlers=handlers,
                                                removable=removable)}, separators=(',', ':')))
            return 0
        if len(argv) == 2 and argv[0] == 'remove' and valid_package(argv[1]) and argv[1] not in HIDDEN:
            signal.signal(signal.SIGALRM, remove_timed_out)
            signal.alarm(REMOVE_LIMIT)
            try:
                platform = Platform()
                if argv[1] not in removable_packages(Packages(platform), [argv[1]]):
                    print(json.dumps({'removed': False, 'detail': 'this application is part of Android'}))
                    return 2
                outcome = remove_package(platform, Tasks(platform), argv[1])
            except (Failure, OSError) as error:
                print(json.dumps({'removed': False, 'detail': str(error)[:120]}))
                return 1
            except Exception as error:
                print(json.dumps({'removed': False, 'detail': remove_crash_detail(error)}))
                return 1
            print(json.dumps(outcome, separators=(',', ':')))
            if outcome['removed']:
                return 0
            return EXIT_CANCELLED if outcome.get('cancelled') else 1
        if argv == ['screen', 'settings']:
            Platform().screen(SETTINGS_ACTION)
            print(json.dumps({'opened': 'settings'}))
            return 0
        if len(argv) == 3 and argv[:2] == ['screen', 'app'] and valid_package(argv[2]) and argv[2] not in HIDDEN:
            Platform().screen(APP_INFO_ACTION, 'package:' + argv[2])
            print(json.dumps({'opened': argv[2]}))
            return 0
        if len(argv) == 3 and argv[0] == 'view' and valid_package(argv[1]) and argv[1] not in HIDDEN:
            token = link_token(argv[2])
            platform = Platform()
            handlers = platform.handlers() if token else {}
            if token is None or token not in handlers.get(argv[1], ()):
                print('android-apps: that application does not handle this link', file=sys.stderr)
                return 2
            platform.view(argv[1], argv[2])
            print(json.dumps({'viewed': argv[1]}))
            return 0
        if len(argv) == 2 and argv[0] == 'launch' and valid_package(argv[1]) and argv[1] not in HIDDEN:
            Platform().launch(argv[1])
            print(json.dumps({'launched': argv[1]}))
            return 0
        if len(argv) == 2 and argv[0] == 'close' and valid_package(argv[1]) and argv[1] not in HIDDEN:
            platform = Platform()
            close_one(platform, Activities(platform), argv[1])
            print(json.dumps({'closed': argv[1]}))
            return 0
        if argv == ['close-all']:
            platform = Platform()
            close_all(platform, Tasks(platform))
            print(json.dumps({'closed': 'all'}))
            return 0
        print('android-apps: usage: list | launch PACKAGE | view PACKAGE URL | remove PACKAGE | close PACKAGE | close-all | watch | ime', file=sys.stderr)
        return 2
    except (Failure, OSError) as error:
        print(f'android-apps: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
