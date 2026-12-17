import struct
from dataclasses import dataclass, field


class ProtocolError(Exception):
    pass


LEVEL_INFO = 0
LEVEL_WARNING = 1
LEVEL_ERROR = 2
LEVEL_DEBUG = 3


@dataclass
class TotalEdges:
    total_edges: int = 0


@dataclass
class BuildStarted:
    parallelism: int = 0
    verbose: bool = False
    critical_path_time: int = 0
    estimated_total_time: int = 0


@dataclass
class BuildFinished:
    pass


@dataclass
class EdgeStarted:
    id: int = 0
    start_time: int = 0
    inputs: list = field(default_factory=list)
    outputs: list = field(default_factory=list)
    desc: str = ''
    command: str = ''
    console: bool = False
    changed_inputs: list = field(default_factory=list)


@dataclass
class EdgeFinished:
    id: int = 0
    end_time: int = 0
    status: int = 0
    output: str = ''
    user_time: int = 0
    system_time: int = 0
    max_rss_kb: int = 0
    tags: str = ''


@dataclass
class Message:
    level: int = LEVEL_INFO
    message: str = ''


MAX_FRAME = 256 * 1024 * 1024


def decode_varint(buf, pos):
    result = 0
    shift = 0
    while True:
        if pos >= len(buf):
            raise ProtocolError('truncated varint')
        byte = buf[pos]
        pos += 1
        result |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return result, pos
        shift += 7
        if shift > 63:
            raise ProtocolError('varint too long')


def decode_sint(value):
    return (value >> 1) ^ -(value & 1)


def iter_fields(buf):
    pos = 0
    end = len(buf)
    while pos < end:
        key, pos = decode_varint(buf, pos)
        number = key >> 3
        wire = key & 7
        if wire == 0:
            value, pos = decode_varint(buf, pos)
        elif wire == 2:
            length, pos = decode_varint(buf, pos)
            if pos + length > end:
                raise ProtocolError('length-delimited field overruns its message')
            value = bytes(buf[pos:pos + length])
            pos += length
        elif wire == 1:
            if pos + 8 > end:
                raise ProtocolError('truncated fixed64')
            value = struct.unpack_from('<Q', buf, pos)[0]
            pos += 8
        elif wire == 5:
            if pos + 4 > end:
                raise ProtocolError('truncated fixed32')
            value = struct.unpack_from('<I', buf, pos)[0]
            pos += 4
        else:
            raise ProtocolError('unsupported wire type %d' % wire)
        yield number, wire, value


def text(value):
    return value.decode('utf-8', 'replace')


def decode_total_edges(buf):
    event = TotalEdges()
    for number, _, value in iter_fields(buf):
        if number == 1:
            event.total_edges = value
    return event


def decode_build_started(buf):
    event = BuildStarted()
    for number, _, value in iter_fields(buf):
        if number == 1:
            event.parallelism = value
        elif number == 2:
            event.verbose = bool(value)
        elif number == 3:
            event.critical_path_time = value
        elif number == 4:
            event.estimated_total_time = value
    return event


def decode_edge_started(buf):
    event = EdgeStarted()
    for number, wire, value in iter_fields(buf):
        if number == 1:
            event.id = value
        elif number == 2:
            event.start_time = value
        elif number == 3 and wire == 2:
            event.inputs.append(text(value))
        elif number == 4 and wire == 2:
            event.outputs.append(text(value))
        elif number == 5 and wire == 2:
            event.desc = text(value)
        elif number == 6 and wire == 2:
            event.command = text(value)
        elif number == 7:
            event.console = bool(value)
        elif number == 8 and wire == 2:
            event.changed_inputs.append(text(value))
    return event


def decode_edge_finished(buf):
    event = EdgeFinished()
    for number, wire, value in iter_fields(buf):
        if number == 1:
            event.id = value
        elif number == 2:
            event.end_time = value
        elif number == 3:
            event.status = decode_sint(value)
        elif number == 4 and wire == 2:
            event.output = text(value)
        elif number == 5:
            event.user_time = value
        elif number == 6:
            event.system_time = value
        elif number == 7:
            event.max_rss_kb = value
        elif number == 14 and wire == 2:
            event.tags = text(value)
    return event


def decode_message(buf):
    event = Message()
    for number, wire, value in iter_fields(buf):
        if number == 1:
            event.level = value
        elif number == 2 and wire == 2:
            event.message = text(value)
    return event


DECODERS = {
    1: decode_total_edges,
    2: decode_build_started,
    3: lambda buf: BuildFinished(),
    4: decode_edge_started,
    5: decode_edge_finished,
    6: decode_message,
}


def decode_status(buf):
    events = []
    for number, wire, value in iter_fields(buf):
        decoder = DECODERS.get(number)
        if decoder is None or wire != 2:
            continue
        events.append(decoder(value))
    return events


def read_exact(stream, size):
    chunks = []
    remaining = size
    while remaining:
        chunk = stream.read(remaining)
        if not chunk:
            break
        chunks.append(chunk)
        remaining -= len(chunk)
    return b''.join(chunks)


def read_frame(stream):
    length = 0
    shift = 0
    first = True
    while True:
        byte = stream.read(1)
        if not byte:
            if first:
                return None
            raise ProtocolError('stream ended inside a frame length')
        first = False
        length |= (byte[0] & 0x7F) << shift
        if not byte[0] & 0x80:
            break
        shift += 7
        if shift > 28:
            raise ProtocolError('frame length is not a varint32')
    if length > MAX_FRAME:
        raise ProtocolError('frame of %d bytes is larger than the limit' % length)
    payload = read_exact(stream, length)
    if len(payload) != length:
        raise ProtocolError('stream ended inside a frame of %d bytes' % length)
    return payload
