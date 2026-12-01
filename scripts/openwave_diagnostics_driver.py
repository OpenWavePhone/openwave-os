import json
import re
import socket
import subprocess
import threading
import time

IAC, SB, SE = 255, 250, 240


def free_port():
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]


def qemu_arguments(port):
    return ['-device', 'virtio-serial-pci,id=openwave-diagnostics',
            '-chardev', f'socket,id=openwave-diagnostics-port,host=127.0.0.1,port={port},server=on,wait=off,telnet=on',
            '-device', 'virtserialport,bus=openwave-diagnostics.0,chardev=openwave-diagnostics-port,name=org.openwave.diagnostics']


class Telnet:
    def __init__(self, port, transcript):
        self.socket = socket.create_connection(('127.0.0.1', port), timeout=10)
        self.buffer = b''
        self.state = 0
        self.transcript = transcript

    def receive(self, timeout):
        self.socket.settimeout(max(0.01, timeout))
        try:
            data = self.socket.recv(65536)
        except socket.timeout:
            return
        if not data:
            raise ConnectionError('the bridge connection closed')
        clean = bytearray()
        for byte in data:
            if self.state == 0:
                if byte == IAC:
                    self.state = 1
                else:
                    clean.append(byte)
            elif self.state == 1:
                self.state = 2 if 251 <= byte <= 254 else 3 if byte == SB else 0
                if byte == IAC:
                    clean.append(byte)
            elif self.state == 2:
                self.state = 0
            elif self.state == 3:
                self.state = 4 if byte == IAC else 3
            else:
                self.state = 0 if byte == SE else 3
        self.buffer += bytes(clean)
        self.transcript.write(bytes(clean).decode(errors='replace'))
        self.transcript.flush()

    def read_until(self, needle, timeout):
        needle = needle.encode()
        deadline = time.monotonic() + timeout
        while needle not in self.buffer:
            left = deadline - time.monotonic()
            if left <= 0:
                raise TimeoutError(f'waited {timeout}s for {needle!r}')
            self.receive(left)
        before, _, after = self.buffer.partition(needle)
        self.buffer = after
        return (before + needle).decode(errors='replace')

    def quiet(self, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.receive(deadline - time.monotonic())
        text, self.buffer = self.buffer.decode(errors='replace'), b''
        return text

    def send(self, data):
        data = data.encode() if isinstance(data, str) else data
        self.transcript.write(f'\n[host sends {data[:80]!r}{"..." if len(data) > 80 else ""}]\n')
        self.socket.sendall(data)

    def command(self, line, timeout=20):
        time.sleep(0.3)
        self.send(line + '\r')
        return self.read_until('logger> ', timeout)

    def close(self):
        self.socket.close()


def listener_addresses(port):
    result = subprocess.run(['ss', '-ltnH', f'sport = :{port}'], capture_output=True, text=True)
    return sorted({line.split()[3] for line in result.stdout.splitlines() if line.strip()})


def check(results, name, passed, detail=''):
    results['checks'].append({'name': name, 'passed': bool(passed), 'detail': detail[:2000]})


def run_enabled(port, output, results):
    with (output / 'diagnostics-transcript.txt').open('w') as transcript:
        client = Telnet(port, transcript)
        try:
            banner = client.read_until('logger> ', 60)
            check(results, 'banner on connect', 'Logger history and application start/stop' in banner, banner)
            text = client.command('help')
            check(results, 'help lists the fixed commands',
                  all(word in text for word in ('show', 'follow', 'launch', 'status', 'apps', 'start APP', 'stop APP', 'quit')), text)
            text = client.command('status')
            check(results, 'status lists the store', 'current.jsonl' in text and 'stored:' in text, text)
            text = client.command('show 5 json')
            records = [json.loads(line) for line in text.splitlines() if line.startswith('{')]
            check(results, 'show returns stored records', 1 <= len(records) <= 5, text)
            client.send('follow source=appd code=app.launch.\r')
            client.read_until('(following', 20)
            followed = client.read_until('app.launch.exec', 120)
            found = re.findall(r'launch=([0-9a-f]{8})', followed)
            check(results, 'follow streams a live launch from the guest', bool(found), followed[-1500:])
            client.send('q')
            client.read_until('(stopped)', 20)
            client.read_until('logger> ', 20)
            if found:
                text = client.command(f'launch {found[-1]}')
                check(results, 'launch timeline for the followed launch',
                      '+      0.0 ms' in text and 'app.launch.exec' in text, text)
            text = client.command('show source=appd json')
            records = [json.loads(line) for line in text.splitlines() if line.startswith('{')]
            check(results, 'source filter returns appd records with kernel identity',
                  bool(records) and all(r.get('source') == 'appd' and 'openwave_appd_t' in r.get('context', '') for r in records),
                  text[-1500:])
            files_running = lambda: re.search(r'com\.openwave\.files\s+(\d+)', client.command('apps'))
            deadline = time.monotonic() + 40
            while files_running() and time.monotonic() < deadline:
                time.sleep(1)
            text = client.command('start com.openwave.files')
            check(results, 'start asks appd to launch Files', 'start requested for com.openwave.files' in text, text)
            running = None
            deadline = time.monotonic() + 30
            while not running and time.monotonic() < deadline:
                time.sleep(1)
                running = files_running()
            check(results, 'apps shows Files running after start', bool(running), str(running))
            text = client.command('stop com.openwave.files')
            check(results, 'stop asks appd to terminate Files', 'stop requested for com.openwave.files' in text, text)
            stopped = False
            deadline = time.monotonic() + 20
            while not stopped and time.monotonic() < deadline:
                time.sleep(1)
                stopped = not files_running()
            check(results, 'Files exits after stop', stopped)
            text = client.command('show 10 source=appd code=app.control.remote json')
            records = [json.loads(line) for line in text.splitlines() if line.startswith('{')]
            check(results, 'appd logs both bridge requests with the bridge as requester',
                  [r.get('status') for r in records][-2:] == ['start', 'stop']
                  and all(r.get('stage') == 'diagnostics' and r.get('app') == 'com.openwave.files' for r in records[-2:]), text)
            text = client.command('stop com.example.missing')
            check(results, 'appd errors are shown', 'Application is not installed' in text, text)
            refused = []
            for line in ('sh', '/bin/sh -c id', '$(id)', '`id`', 'show; id', 'show | id', 'show app=$(id)', '!id'):
                reply = client.command(line)
                refused.append('error:' in reply)
            check(results, 'shell syntax is refused (no command execution)', all(refused), str(refused))
            text = client.command('x' * 2000)
            check(results, 'overlong input is rejected', 'line too long' in text, text[-300:])
            client.send(b'\x00\x01\x1b[A\x1b[D\x80\xfe')
            text = client.command('status')
            check(results, 'binary input is ignored and the bridge keeps answering', 'stored:' in text, text[-300:])
            text = client.command('show severity=loud')
            check(results, 'malformed filter is rejected', 'unknown severity' in text, text)
            client.send('quit\r')
            text = client.read_until('logger> ', 20)
            check(results, 'quit ends the session', 'Session ended' in text, text)
        finally:
            client.close()


def run_disabled(port, output, results):
    with (output / 'diagnostics-transcript.txt').open('w') as transcript:
        client = Telnet(port, transcript)
        try:
            client.send('help\r')
            text = client.quiet(15)
            check(results, 'no bridge answers when openwave.diagnostics=1 is absent', 'logger>' not in text, text)
        finally:
            client.close()


class Driver:
    def __init__(self, port, output, enabled):
        self.port, self.output, self.enabled = port, output, enabled
        self.results = {'port': port, 'enabled': enabled, 'checks': [], 'error': None}
        self.thread = None

    def start(self):
        if self.thread:
            return
        self.results['listener_addresses'] = listener_addresses(self.port)
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        try:
            (run_enabled if self.enabled else run_disabled)(self.port, self.output, self.results)
        except Exception as error:
            self.results['error'] = f'{type(error).__name__}: {error}'
        self.write()

    def write(self):
        (self.output / 'diagnostics.json').write_text(json.dumps(self.results, indent=2) + '\n')

    def finish(self, timeout=30):
        if self.thread:
            self.thread.join(timeout)
        self.write()
        addresses = self.results.get('listener_addresses', [])
        return (self.thread is not None and self.results['error'] is None
                and bool(self.results['checks']) and all(c['passed'] for c in self.results['checks'])
                and bool(addresses) and all(a.startswith('127.0.0.1:') for a in addresses))
