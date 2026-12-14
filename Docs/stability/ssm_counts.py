"""Static SSMO count reconstruction for the reviewed loader. No asset export."""
import math
import struct
import zlib


class Cursor:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def take(self, size):
        start = self.pos
        self.pos += size
        if size < 0 or self.pos > len(self.data):
            raise ValueError('Invalid field length or truncated SSMO')
        return self.data[start:self.pos]

    def count(self):
        value, = struct.unpack('<h', self.take(2))
        if value < 0:
            raise ValueError('Negative SSMO count')
        return value

    def name(self):
        return self.take(self.count()).split(b'\0', 1)[0]

    def properties(self, count):
        for _ in range(count):
            self.take(1)
            key = self.name()
            self.name()
            yield key.lower()


def payload(data, mode):
    if mode == 0:
        return data[22:]
    if mode != 1 or len(data) < 30:
        raise ValueError('Unsupported SSMO payload header')
    size, stored = struct.unpack_from('<II', data, 22)
    if stored != len(data)-30 or size > 64*1024*1024:
        raise ValueError('Review SSMO sizes or audit memory limit')
    if size == stored:
        return data[30:]
    decoder = zlib.decompressobj()
    raw = decoder.decompress(data[30:], size+1)
    if len(raw) != size or not decoder.eof or decoder.unused_data:
        raise ValueError('SSMO payload size or stream mismatch')
    return raw


def source(data):
    """The face audit remains usable without decoding the animation stream."""
    if len(data) < 22 or data[:4] != b'SSMO':
        raise ValueError('Expected SSMO header')
    kind, mode, nv, nf, skins, frames, animations, groups, properties = struct.unpack_from(
        '<9h', data, 4)
    if min(nv, nf, skins, frames, animations, groups, properties) < 0:
        raise ValueError('Negative SSMO header count')
    c = Cursor(payload(data, mode))
    faces = list(struct.iter_unpack('<3h26xh2x', c.take(nf*36)))
    invalid = sum(v < 0 or v >= nv for face in faces for v in face[:3])
    return (nv, nf), invalid, faces, c


def prepare(data, faces, c, *, hidden_masks=None, group_flags=None, group_names=None, tracks=None):
    """Return counts and grouped ID triples in modeled emission order."""
    kind, _, nv, nf, skins, frames, animations, groups, properties = struct.unpack_from(
        '<9h', data, 4)
    for _ in range(skins):
        c.take(4)
        c.name()
    if kind not in (1, 2) or not frames:
        raise ValueError('Unsupported SSMO frame layout')
    # Partition by equality of all frame triples (0051DF00, +94 == 0).
    # Axis permutation and negation preserve equality for ordinary finite
    # values. Signed fixed-point triples share an exact factor of 1/64.
    ids = [0] * nv
    vertex = struct.Struct('<3f' if kind == 1 else '<3h')
    for _ in range(frames):
        c.take(8)
        c.name()
        visibility = c.take(groups)
        if hidden_masks is not None:
            # PreShell later appends bytes of 1, preserving all original
            # bytes. No generated group belongs to this set of zeroes.
            hidden_masks.add(frozenset(i for i, byte in enumerate(visibility) if not byte))
        classes = {}
        for i, xyz in enumerate(vertex.iter_unpack(c.take(nv*vertex.size))):
            if kind == 1 and not all(map(math.isfinite, xyz)):
                raise ValueError('Nonfinite SSMO vertex')
            ids[i] = classes.setdefault((ids[i], xyz), len(classes))
    for _ in range(animations):
        c.take(8)
        keys = c.count()
        c.name()
        if tracks is None:
            c.take(6*keys)
        else:
            # 0051AC30..91 copies two arrays, not interleaved six-byte records.
            order = struct.unpack(f'<{keys}h', c.take(2*keys))
            durations = struct.unpack(f'<{keys}f', c.take(4*keys))
            tracks.append((order, durations))
    flagged = set()
    for group in range(groups):
        flags, = struct.unpack('<I', c.take(4))
        if group_flags is not None:
            group_flags.append(flags)
        if flags & 0x400:
            flagged.add(group)
        c.take(4)
        name = c.name()
        if group_names is not None:
            group_names.append(name)
        for _ in range(c.count()):
            c.take(2)
            c.name()
        set(c.properties(c.count()))
    tags = set(c.properties(properties))
    if c.pos != len(c.data):
        raise ValueError('Unconsumed SSMO bytes, review layout')
    extra = [f for f in faces if f[3] in flagged] if b'preshell' in tags else []
    copied = {ids[v] for f in extra for v in f[:3]}
    counts = len(set(ids)) + len(copied), nf + len(extra)
    if max(counts) > 32767:
        raise ValueError('Predicted count exceeds signed word')
    grouped = [[] for _ in range(groups)]
    for a, b, d, g in faces:
        if not 0 <= g < groups:
            raise ValueError('Unassigned face, review group accounting')
        grouped[g].append((ids[a], ids[b], ids[d]))
    # Selected ordinals are collected in file order. Copied vertices are
    # numbered by increasing merged ID, with the first two corners swapped.
    remap = {v: len(classes)+i for i, v in enumerate(sorted(copied))}
    for start in range(0, len(extra), 500):
        grouped.append([(remap[ids[b]], remap[ids[a]], remap[ids[d]])
                        for a, b, d, g in extra[start:start+500]])
    return counts, bool(extra), grouped


def predict(data, faces, c):
    return prepare(data, faces, c)[:2]
