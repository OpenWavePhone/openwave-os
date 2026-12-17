import os
import queue
import select
import threading

from . import protocol


class NinjaReader:
    def __init__(self, fifo, on_events, on_error, queue_limit=65536):
        self.fifo = fifo
        self.on_events = on_events
        self.on_error = on_error
        self.queue = queue.Queue(maxsize=queue_limit)
        self.dropped = 0
        self.frames = 0
        self.raw_sink = None
        self.cancelled = threading.Event()
        self.connected = threading.Event()
        self.reader_done = threading.Event()
        self.consumer_done = threading.Event()
        self.reader = threading.Thread(target=self.read_loop, name='ninja-reader', daemon=True)
        self.consumer = threading.Thread(target=self.consume_loop, name='ninja-consumer', daemon=True)

    def start(self):
        if not os.path.exists(self.fifo):
            os.mkfifo(self.fifo, 0o600)
        self.reader.start()
        self.consumer.start()

    def read_loop(self):
        try:
            stream = self.open_fifo()
            if stream is None:
                return
            with stream:
                while True:
                    try:
                        payload = protocol.read_frame(stream)
                    except protocol.ProtocolError as error:
                        self.report('ninja frontend stream: %s' % error)
                        self.drain(stream)
                        return
                    if payload is None:
                        return
                    self.frames += 1
                    self.tee(payload)
                    try:
                        events = protocol.decode_status(payload)
                    except protocol.ProtocolError as error:
                        self.report('malformed frontend message skipped: %s' % error)
                        continue
                    self.offer(events)
        except OSError as error:
            self.report('ninja frontend pipe failed: %s' % error)
        finally:
            self.reader_done.set()
            self.queue.put(None)

    def open_fifo(self):
        fd = os.open(self.fifo, os.O_RDONLY | os.O_NONBLOCK)
        stream = os.fdopen(fd, 'rb', buffering=0)
        while not self.cancelled.is_set():
            ready, _, _ = select.select([stream], [], [], 0.1)
            if ready:
                self.connected.set()
                os.set_blocking(fd, True)
                return stream
        stream.close()
        return None

    def tee(self, payload):
        sink = self.raw_sink
        if sink is None:
            return
        try:
            sink(payload)
        except Exception as error:
            self.raw_sink = None
            self.report('progress log disabled: %s' % error)

    def drain(self, stream):
        try:
            while stream.read(65536):
                pass
        except OSError:
            pass

    def offer(self, events):
        try:
            self.queue.put_nowait(events)
        except queue.Full:
            self.dropped += len(events)

    def report(self, message):
        try:
            self.on_error(message)
        except Exception:
            pass

    def consume_loop(self):
        try:
            while True:
                events = self.queue.get()
                if events is None:
                    return
                try:
                    self.on_events(events)
                except Exception as error:
                    self.report('frontend consumer failed: %r' % (error,))
        finally:
            self.consumer_done.set()

    def close(self, drain_timeout=60.0):
        if not self.connected.wait(0.5):
            self.cancelled.set()
        self.reader_done.wait(drain_timeout)
        if not self.reader_done.is_set():
            self.cancelled.set()
            self.report('ninja frontend stream did not finish after %ds' % drain_timeout)
        self.reader_done.wait(1.0)
        self.consumer_done.wait(5.0)
        try:
            os.unlink(self.fifo)
        except OSError:
            pass
