"""Optional read-only comparison with a second dump of the exact December AV.

Called after incident.py validates the archived dump and image. No process,
live capture, raw heap export or fallback to guessed addresses.
"""
import struct


def matched_memory(stream, captured, thread, registers):
    """Require the same x86 AV, code, frames and copies before any heap read."""
    end = stream.seek(0, 2)

    def read(pos, size):
        if pos < 0 or pos+size > end:
            raise ValueError('Dump range outside file')
        stream.seek(pos)
        data = stream.read(size)
        if len(data) != size:
            raise ValueError('Incomplete dump read')
        return data

    def fields(pos, fmt):
        return struct.unpack('<'+fmt, read(pos, struct.calcsize('<'+fmt)))

    signature, count, directory = fields(0, '4s4xII')
    if signature != b'MDMP' or not 1 <= count <= 4096:
        raise ValueError('Expected a minidump directory')
    streams = {}
    for i in range(count):
        kind, size, start = fields(directory+i*12, 'III')
        if kind in (5, 6, 7, 9):
            if kind in streams or start+size > end:
                raise ValueError('Duplicate or truncated dump stream')
            streams[kind] = start, size

    def require(kind, minimum):
        start, size = streams.get(kind, (0, 0))
        if size < minimum:
            raise ValueError(f'Missing or short stream {kind}')
        return start

    ex = require(6, 168)
    tid, code, ip, nargs, access, address = fields(ex, 'I4xI12xQI4xQQ')
    size, ctx = fields(ex+160, 'II')
    if (fields(require(7, 2), 'H') != (0,) or size != 716 or nargs < 2
            or (tid, code, ip, access, address) != (thread, 0xC0000005, 0x528DCA, 0, 608)
            or read(ctx+156, 48) != registers):
        raise ValueError('Different exception or register context')

    # Stream 5 gives an RVA per range. Stream 9 uses a cumulative file
    # position, including ranges that contain no requested addresses.
    ranges = []
    for kind in (5, 9):
        if kind not in streams:
            continue
        header = 4 if kind == 5 else 16
        start = require(kind, header)
        if kind == 5:
            n, = fields(start, 'I')
        else:
            n, offset = fields(start, 'QQ')
        if n > 1_000_000 or header+16*n > streams[kind][1]:
            raise ValueError('Unsupported memory descriptor count or extent')
        for i in range(n):
            descriptor = start+header+16*i
            if kind == 5:
                va, length, offset = fields(descriptor, 'QII')
            else:
                va, length = fields(descriptor, 'QQ')
            if offset+length > end or va+length > 2**64:
                raise ValueError('Truncated or wrapping memory range')
            ranges.append((va, va+length, offset))
            offset += length

    def memory(va, length):
        result = [None]*length
        for start, stop, offset in ranges:
            if start >= va+length or stop <= va:
                continue
            left, right = max(start, va), min(stop, va+length)
            for i, value in enumerate(read(offset+left-start, right-left), left-va):
                if result[i] not in (None, value):
                    raise ValueError(f'Conflicting captured bytes at {va+i:08X}')
                result[i] = value
        return None if None in result else bytes(result)

    for va, size in ((ip-128, 256), (0x1AF768, 48), (0x1AF7FC, 80), (0x1AF860, 20)):
        if memory(va, size) != captured(va, size):
            raise ValueError(f'Missing or different code or frame at {va:08X}')
    return memory


def compare(memory, captured):
    """At most 52 distinct heap bytes. Never chase a mismatched binding or bad ID."""
    binding = memory(0x115A134C, 16)
    if binding is None:
        return ['Binding unavailable, no index or point inference']
    points, count, faces, sent = struct.unpack('<4I', binding)
    if (points, count, faces, sent) != (0x0EC59348, 372, 0x0EB75020, 628):
        return ['Binding differs from December frame, check binding or timing first']
    lines = ['Binding matches the December frame']
    ids = [None]*3
    matches = invalid = changed = 0
    for corner in (2, 0, 1):
        raw = memory(faces+608*12+corner*4, 4)
        if raw is None:
            lines.append(f'Corner {corner+1} ID missing')
            continue
        j, = struct.unpack('<i', raw)
        ids[corner] = j
        if not 0 <= j < count:
            lines.append(f'Corner {corner+1} ID {j} outside allocation, skipped point read')
            invalid += 1
            continue
        pair = memory(points+8*j, 8)
        if pair is None:
            outcome = 'unavailable'
        elif pair == captured(0x1AF818+8*corner, 8):
            outcome = 'matches extreme copy'
            matches += 1
        else:
            outcome = 'differs from stack copy'
            changed += 1
        lines.append(f'Corner {corner+1} ID {j} in range, pair {outcome}')
    if None not in ids:
        lines.append('Signed IDs in gather order ' + ' '.join(map(str, ids)))
    if invalid:
        lines.append('Invalid ID excludes an all-valid gather')
    if invalid == 3:
        lines.append('All IDs outside allocation, check face construction or later changes')
    if matches:
        lines.append('At least one in-range extreme pair, excludes purely out-of-array reads')
    if matches == 3:
        lines.append('All three extreme pairs in allocation, test producer dimensions and later writes')
    if changed or len(set(ids)-{None}) != len(ids)-ids.count(None):
        lines.append('Inconsistent with unchanged distinct copies, review timing and storage')
    return lines
