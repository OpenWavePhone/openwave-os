import os
import re
import threading
import time

LABEL_SUFFIX = re.compile(r'^(?P<mnemonic>.+?) //\S*$')


def clean_description(description, command):
    text = description.strip()
    if not text:
        return command.strip().split('\n', 1)[0]
    match = LABEL_SUFFIX.match(text)
    if match:
        return match.group('mnemonic')
    return text


class Action:
    def __init__(self, id, description, command, outputs, inputs, console, start_ms):
        self.id = id
        self.description = description
        self.command = command
        self.outputs = outputs
        self.inputs = inputs
        self.console = console
        self.start_ms = start_ms
        self.started = time.monotonic()
        self.slot = 0
        self.header_printed = False


class ActionResult:
    def __init__(self, action, status, output, end_ms):
        self.action = action
        self.status = status
        self.output = output
        self.end_ms = end_ms
        self.duration = max(0.0, (end_ms - action.start_ms) / 1000.0)

    @property
    def failed(self):
        return self.status != 0


class Counts:
    def __init__(self, total, finished, running, failed):
        self.total = total
        self.finished = finished
        self.running = running
        self.failed = failed

    @property
    def percent(self):
        if self.total <= 0:
            return 0
        return min(100, self.finished * 100 // self.total)


class StatusOutput:
    def start_action(self, action, counts):
        pass

    def finish_action(self, result, counts):
        pass

    def message(self, level, text):
        pass

    def notice(self, text):
        pass

    def total_changed(self, counts):
        pass

    def finish(self, counts):
        pass


class StatusManager:
    def __init__(self, outputs, on_output_error=None):
        self.outputs = list(outputs)
        self.on_output_error = on_output_error
        self.lock = threading.RLock()
        self.total = 0
        self.finished = 0
        self.failed = 0
        self.running = {}
        self.slots = []
        self.parallelism = 0
        self.build_started = False
        self.build_finished = False
        self.malformed = 0
        self.unknown_finishes = 0

    def counts(self):
        return Counts(self.total, self.finished, len(self.running), self.failed)

    def dispatch(self, method, *args):
        for output in list(self.outputs):
            try:
                getattr(output, method)(*args)
            except Exception as error:
                self.outputs.remove(output)
                if self.on_output_error:
                    self.on_output_error('%s disabled after %r' % (type(output).__name__, error))

    def add_output(self, output):
        with self.lock:
            self.outputs.append(output)

    def handle(self, events):
        for event in events:
            name = type(event).__name__
            handler = getattr(self, 'on_' + name, None)
            if handler:
                handler(event)

    def on_BuildStarted(self, event):
        with self.lock:
            self.build_started = True
            self.parallelism = event.parallelism

    def on_TotalEdges(self, event):
        with self.lock:
            self.total = event.total_edges
            self.dispatch('total_changed', self.counts())

    def next_slot(self):
        for index, used in enumerate(self.slots):
            if not used:
                self.slots[index] = True
                return index
        self.slots.append(True)
        return len(self.slots) - 1

    def on_EdgeStarted(self, event):
        with self.lock:
            description = clean_description(event.desc, event.command)
            if [os.path.basename(path) for path in event.outputs] == ['build.ninja.stamp']:
                description = 'GN: ' + description
            action = Action(event.id, description, event.command, event.outputs, event.inputs,
                            event.console, event.start_time)
            action.slot = self.next_slot()
            self.running[event.id] = action
            self.dispatch('start_action', action, self.counts())

    def on_EdgeFinished(self, event):
        with self.lock:
            action = self.running.pop(event.id, None)
            if action is None:
                self.unknown_finishes += 1
                return
            self.slots[action.slot] = False
            self.finished += 1
            result = ActionResult(action, event.status, event.output, event.end_time)
            if result.failed:
                self.failed += 1
            self.dispatch('finish_action', result, self.counts())

    def on_Message(self, event):
        with self.lock:
            self.dispatch('message', event.level, event.message)

    def on_BuildFinished(self, event):
        with self.lock:
            self.build_finished = True

    def notice(self, text):
        with self.lock:
            self.dispatch('notice', text)

    def cancel_running(self, reason):
        with self.lock:
            for action in list(self.running.values()):
                self.slots[action.slot] = False
                self.finished += 1
                self.failed += 1
                result = ActionResult(action, 1, reason, action.start_ms)
                self.dispatch('finish_action', result, self.counts())
            self.running.clear()

    def finish(self):
        with self.lock:
            self.dispatch('finish', self.counts())
