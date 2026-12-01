#!/usr/bin/env python3
import argparse
import errno
import fcntl
import json
import os
import select
import socket
import struct
import sys
import time

EVENT = struct.Struct('llHHi')
EV_SYN, EV_KEY, EV_REL, EV_ABS = 0x00, 0x01, 0x02, 0x03
SYN_REPORT = 0
REL_X, REL_Y, REL_HWHEEL, REL_WHEEL = 0x00, 0x01, 0x06, 0x08
ABS_X, ABS_Y = 0x00, 0x01
ABS_MT_SLOT, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID = 0x2f, 0x35, 0x36, 0x39
BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_TOUCH = 0x110, 0x111, 0x112, 0x14a
QMP_MAX = 0x7fff
BUTTONS = {BTN_LEFT: 'left', BTN_RIGHT: 'right', BTN_MIDDLE: 'middle'}
KEYS = {
    1: 'esc', 2: '1', 3: '2', 4: '3', 5: '4', 6: '5', 7: '6', 8: '7', 9: '8', 10: '9', 11: '0', 12: 'minus',
    13: 'equal', 14: 'backspace', 15: 'tab', 16: 'q', 17: 'w', 18: 'e', 19: 'r', 20: 't', 21: 'y', 22: 'u',
    23: 'i', 24: 'o', 25: 'p', 26: 'bracket_left', 27: 'bracket_right', 28: 'ret', 29: 'ctrl', 30: 'a',
    31: 's', 32: 'd', 33: 'f', 34: 'g', 35: 'h', 36: 'j', 37: 'k', 38: 'l', 39: 'semicolon', 40: 'apostrophe',
    41: 'grave_accent', 42: 'shift', 43: 'backslash', 44: 'z', 45: 'x', 46: 'c', 47: 'v', 48: 'b', 49: 'n',
    50: 'm', 51: 'comma', 52: 'dot', 53: 'slash', 54: 'shift_r', 56: 'alt', 57: 'spc', 58: 'caps_lock',
    97: 'ctrl_r', 100: 'alt_r', 102: 'home', 103: 'up', 104: 'pgup', 105: 'left', 106: 'right', 107: 'end',
    108: 'down', 109: 'pgdn', 110: 'insert', 111: 'delete', 113: 'audiomute', 114: 'volumedown',
    115: 'volumeup', 125: 'meta_l', 126: 'meta_r',
}


def ioc(direction, number, size):
    return (direction << 30) | (size << 16) | (ord('E') << 8) | number


def device_name(fd):
    buffer = bytearray(256)
    try:
        fcntl.ioctl(fd, ioc(2, 0x06, len(buffer)), buffer)
    except OSError:
        return ''
    return bytes(buffer).split(b'\0', 1)[0].decode(errors='replace')


def absinfo(fd, axis):
    buffer = bytearray(24)
    try:
        fcntl.ioctl(fd, ioc(2, 0x40 + axis, 24), buffer)
    except OSError:
        return None
    value, minimum, maximum, _, _, _ = struct.unpack('6i', buffer)
    return (minimum, maximum) if maximum > minimum else None


class Qmp:
    def __init__(self, path):
        self.socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.socket.connect(path)
        self.buffer = b''
        self.read_message()
        self.command('qmp_capabilities')

    def read_message(self):
        while b'\n' not in self.buffer:
            chunk = self.socket.recv(65536)
            if not chunk:
                raise ConnectionError('QEMU closed the control socket')
            self.buffer += chunk
        line, self.buffer = self.buffer.split(b'\n', 1)
        return json.loads(line)

    def command(self, name, arguments=None):
        message = {'execute': name}
        if arguments:
            message['arguments'] = arguments
        self.socket.sendall(json.dumps(message).encode() + b'\n')
        while True:
            reply = self.read_message()
            if 'return' in reply or 'error' in reply:
                return reply

    def drain(self):
        self.socket.setblocking(False)
        try:
            while True:
                chunk = self.socket.recv(65536)
                if not chunk:
                    raise ConnectionError('QEMU closed the control socket')
                self.buffer += chunk
        except BlockingIOError:
            pass
        finally:
            self.socket.setblocking(True)
        while b'\n' in self.buffer:
            _, self.buffer = self.buffer.split(b'\n', 1)

    def events(self, events):
        if events:
            reply = self.command('input-send-event', {'events': events})
            if 'error' in reply:
                print('stream-input: QEMU refused input:', reply['error'].get('desc'), file=sys.stderr)


class Device:
    def __init__(self, path, fd, name):
        self.path, self.fd, self.name = path, fd, name
        self.ranges = {axis: absinfo(fd, axis) for axis in (ABS_X, ABS_Y, ABS_MT_POSITION_X, ABS_MT_POSITION_Y)}
        self.slot = 0


class Bridge:
    def __init__(self, qmp, width, height):
        self.qmp, self.width, self.height = qmp, width, height
        self.devices = {}
        self.x = self.y = QMP_MAX // 2
        self.pending = []
        self.moved = False
        self.touching = False

    def scan(self):
        for entry in sorted(os.listdir('/dev/input')):
            path = '/dev/input/' + entry
            if not entry.startswith('event') or path in self.devices:
                continue
            try:
                fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_CLOEXEC)
            except OSError:
                continue
            name = device_name(fd)
            wanted = ('passthrough' in name.lower() or name.startswith('Sunshine')) and 'gamepad' not in name.lower() \
                and 'controller' not in name.lower() and 'libvirtualhid' not in name.lower()
            if not wanted:
                os.close(fd)
                continue
            try:
                fcntl.ioctl(fd, ioc(1, 0x90, 4), 1)
            except OSError as error:
                print(f'stream-input: cannot take {name} ({path}): {error}', file=sys.stderr)
                os.close(fd)
                continue
            self.devices[path] = Device(path, fd, name)
            print(f'stream-input: forwarding {name} ({path}) to OpenWave', file=sys.stderr)

    def scale(self, device, axis, value):
        limits = device.ranges.get(axis)
        if not limits:
            return None
        minimum, maximum = limits
        return max(0, min(QMP_MAX, round((value - minimum) * QMP_MAX / (maximum - minimum))))

    def move(self):
        self.moved = True

    def button(self, name, down):
        self.pending.append({'type': 'btn', 'data': {'down': down, 'button': name}})

    def handle(self, device, kind, code, value):
        if kind == EV_ABS:
            if code == ABS_MT_SLOT:
                device.slot = value
                return
            if code in (ABS_MT_POSITION_X, ABS_MT_POSITION_Y) and device.slot != 0:
                return
            scaled = self.scale(device, code, value)
            if code in (ABS_X, ABS_MT_POSITION_X) and scaled is not None:
                self.x = scaled
                self.move()
            elif code in (ABS_Y, ABS_MT_POSITION_Y) and scaled is not None:
                self.y = scaled
                self.move()
            elif code == ABS_MT_TRACKING_ID and device.slot == 0:
                down = value >= 0
                if down != self.touching:
                    self.touching = down
                    self.move()
                    self.button('left', down)
        elif kind == EV_REL:
            if code == REL_X:
                self.x = max(0, min(QMP_MAX, self.x + round(value * QMP_MAX / self.width)))
                self.move()
            elif code == REL_Y:
                self.y = max(0, min(QMP_MAX, self.y + round(value * QMP_MAX / self.height)))
                self.move()
            elif code == REL_WHEEL and value:
                name = 'wheel-up' if value > 0 else 'wheel-down'
                self.button(name, True)
                self.button(name, False)
        elif kind == EV_KEY:
            if code == BTN_TOUCH:
                if bool(value) != self.touching:
                    self.touching = bool(value)
                    self.move()
                    self.button('left', self.touching)
            elif code in BUTTONS and value in (0, 1):
                self.button(BUTTONS[code], bool(value))
            elif code in KEYS and value in (0, 1):
                self.pending.append({'type': 'key', 'data': {'down': bool(value), 'key': {'type': 'qcode', 'data': KEYS[code]}}})
        elif kind == EV_SYN and code == SYN_REPORT:
            events = [{'type': 'abs', 'data': {'axis': 'x', 'value': self.x}},
                      {'type': 'abs', 'data': {'axis': 'y', 'value': self.y}}] if self.moved else []
            events, self.pending, self.moved = events + self.pending, [], False
            self.qmp.events(events)

    def run(self):
        next_scan = 0.0
        while True:
            now = time.monotonic()
            if now >= next_scan:
                self.scan()
                next_scan = now + 1.0
            ready, _, _ = select.select([d.fd for d in self.devices.values()] + [self.qmp.socket], [], [], 1.0)
            if self.qmp.socket in ready:
                self.qmp.drain()
            for device in [d for d in self.devices.values() if d.fd in ready]:
                try:
                    data = os.read(device.fd, EVENT.size * 64)
                except OSError as error:
                    if error.errno in (errno.EAGAIN, errno.EINTR):
                        continue
                    print(f'stream-input: {device.name} went away', file=sys.stderr)
                    os.close(device.fd)
                    del self.devices[device.path]
                    continue
                for offset in range(0, len(data) - EVENT.size + 1, EVENT.size):
                    _, _, kind, code, value = EVENT.unpack_from(data, offset)
                    self.handle(device, kind, code, value)


def main():
    parser = argparse.ArgumentParser(description='Forward Sunshine virtual input into the OpenWave VM')
    parser.add_argument('--qmp', required=True)
    parser.add_argument('--resolution', default='544x960')
    args = parser.parse_args()
    width, height = (int(part) for part in args.resolution.split('x'))
    deadline = time.monotonic() + 120
    while not os.path.exists(args.qmp):
        if time.monotonic() > deadline:
            sys.exit('stream-input: QEMU control socket never appeared')
        time.sleep(0.5)
    Bridge(Qmp(args.qmp), width, height).run()


if __name__ == '__main__':
    main()
