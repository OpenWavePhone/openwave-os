def varint(value):
    out = bytearray()
    while value >= 0x80:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)
    return bytes(out)


def tag(field, wire):
    return varint((field << 3) | wire)


def uint(field, value):
    return tag(field, 0) + varint(value)


def sint(field, value):
    return tag(field, 0) + varint((value << 1) ^ (value >> 31) if value >= 0 else ((-value) << 1) - 1)


def string(field, text):
    data = text.encode()
    return tag(field, 2) + varint(len(data)) + data


def message(field, payload):
    return tag(field, 2) + varint(len(payload)) + payload


def frame(payload):
    return varint(len(payload)) + payload


def total_edges(count):
    return message(1, uint(1, count))


def build_started(parallelism=2):
    return message(2, uint(1, parallelism))


def build_finished():
    return message(3, b'')


def edge_started(id, desc, command='true', start=0, outputs=('o',), console=False):
    payload = uint(1, id) + uint(2, start)
    for output in outputs:
        payload += string(4, output)
    payload += string(5, desc) + string(6, command)
    if console:
        payload += uint(7, 1)
    return message(4, payload)


def edge_finished(id, status=0, output='', end=10):
    return message(5, uint(1, id) + uint(2, end) + sint(3, status) + string(4, output))


def info(text, level=0):
    return message(6, uint(1, level) + string(2, text))
