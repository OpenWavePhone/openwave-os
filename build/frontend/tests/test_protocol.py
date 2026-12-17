import io
import os
import tempfile
import threading
import time
import unittest

from build.frontend import ninja_reader, protocol
from build.frontend.tests import wire


class DecodeTests(unittest.TestCase):
    def test_every_event_type_is_decoded(self):
        payload = (wire.total_edges(7) + wire.build_started(4) +
                   wire.edge_started(3, 'target C++: appd', 'cc -c a.c', 5, ('a.o',)) +
                   wire.edge_finished(3, 0, 'warn', 99) + wire.info('hello', protocol.LEVEL_WARNING) +
                   wire.build_finished())
        events = protocol.decode_status(payload)
        names = [type(e).__name__ for e in events]
        self.assertEqual(names, ['TotalEdges', 'BuildStarted', 'EdgeStarted', 'EdgeFinished', 'Message', 'BuildFinished'])
        self.assertEqual(events[0].total_edges, 7)
        self.assertEqual(events[1].parallelism, 4)
        self.assertEqual(events[2].desc, 'target C++: appd')
        self.assertEqual(events[2].outputs, ['a.o'])
        self.assertEqual(events[3].output, 'warn')
        self.assertEqual(events[4].level, protocol.LEVEL_WARNING)

    def test_negative_status_uses_zigzag(self):
        events = protocol.decode_status(wire.edge_finished(1, status=-3))
        self.assertEqual(events[0].status, -3)

    def test_unknown_fields_are_ignored(self):
        payload = wire.uint(99, 5) + wire.total_edges(2)
        events = protocol.decode_status(payload)
        self.assertEqual(len(events), 1)

    def test_truncated_nested_message_is_rejected(self):
        broken = wire.tag(4, 2) + wire.varint(50) + b'abc'
        with self.assertRaises(protocol.ProtocolError):
            protocol.decode_status(broken)

    def test_frames_reject_truncation_and_oversize(self):
        stream = io.BytesIO(wire.frame(wire.total_edges(1))[:-1])
        with self.assertRaises(protocol.ProtocolError):
            protocol.read_frame(stream)
        self.assertIsNone(protocol.read_frame(io.BytesIO(b'')))
        with self.assertRaises(protocol.ProtocolError):
            protocol.read_frame(io.BytesIO(b'\x80\x80\x80\x80\x80\x80'))
        with self.assertRaises(protocol.ProtocolError):
            protocol.read_frame(io.BytesIO(wire.varint(protocol.MAX_FRAME + 1)))


class ReaderTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.fifo = os.path.join(self.temp.name, 'fifo')

    def write_frames(self, payloads, truncate=False):
        with open(self.fifo, 'wb', buffering=0) as stream:
            for payload in payloads:
                data = wire.frame(payload)
                stream.write(data[:-2] if truncate else data)

    def test_events_flow_and_a_failing_consumer_does_not_stop_the_stream(self):
        seen = []
        errors = []

        def consume(events):
            seen.extend(events)
            raise RuntimeError('renderer failed')

        reader = ninja_reader.NinjaReader(self.fifo, consume, errors.append)
        reader.start()
        self.write_frames([wire.total_edges(1), wire.total_edges(2), wire.total_edges(3)])
        reader.close()
        self.assertEqual([e.total_edges for e in seen], [1, 2, 3])
        self.assertEqual(len(errors), 3)

    def test_a_blocked_consumer_never_blocks_the_writer(self):
        release = threading.Event()
        seen = []

        def consume(events):
            release.wait(20)
            seen.extend(events)

        reader = ninja_reader.NinjaReader(self.fifo, consume, lambda text: None, queue_limit=4)
        reader.start()
        started = time.monotonic()
        self.write_frames([wire.total_edges(i) for i in range(2000)])
        self.assertLess(time.monotonic() - started, 10)
        release.set()
        reader.close()
        self.assertGreater(reader.dropped, 0)
        self.assertEqual(reader.frames, 2000)

    def test_truncated_stream_is_reported_and_closed(self):
        errors = []
        reader = ninja_reader.NinjaReader(self.fifo, lambda events: None, errors.append)
        reader.start()
        self.write_frames([wire.total_edges(1)], truncate=True)
        reader.close()
        self.assertTrue(any('stream' in text for text in errors))

    def test_malformed_message_is_skipped_and_following_ones_survive(self):
        errors = []
        seen = []
        reader = ninja_reader.NinjaReader(self.fifo, seen.extend, errors.append)
        reader.start()
        broken = wire.tag(4, 2) + wire.varint(50) + b'abc'
        self.write_frames([broken, wire.total_edges(9)])
        reader.close()
        self.assertEqual([e.total_edges for e in seen], [9])
        self.assertTrue(any('malformed' in text for text in errors))

    def test_close_returns_quickly_when_ninja_never_connected(self):
        reader = ninja_reader.NinjaReader(self.fifo, lambda events: None, lambda text: None)
        reader.start()
        started = time.monotonic()
        reader.close()
        self.assertLess(time.monotonic() - started, 3)
        self.assertFalse(os.path.exists(self.fifo))

    def test_raw_sink_receives_every_payload(self):
        raw = []
        reader = ninja_reader.NinjaReader(self.fifo, lambda events: None, lambda text: None)
        reader.raw_sink = raw.append
        reader.start()
        self.write_frames([wire.total_edges(1), wire.build_finished()])
        reader.close()
        self.assertEqual(len(raw), 2)


if __name__ == '__main__':
    unittest.main()
