"""Conditional December receiver bounds. Never dereference a derived address."""
from struct import unpack

from .clip_receiver import receiver_layout, receiver_sample


def capacity(count):
    """Slots after successful appends from empty, with default growth."""
    if not 0 <= count <= 483:
        raise ValueError('Outside receiver count guard')
    slots = 0
    for old in range(count):
        if old == slots:
            slots = 1 if old == 0 else old + min(1024, max(4, old // 8))
    return slots


def branch_two(words):
    shape = receiver_layout(words)
    if not shape or shape[0] != 2:
        raise ValueError('Expected branch two loop residues')
    n = shape[1]
    return n, words[2] + 12 - n*32, words[0] - n*36


def check_spans(spans, ranges):
    """Half-open live extents, including unused capacity. Report any dump overlap."""
    end = 0
    present = []
    for start, size, label in sorted(spans):
        if start <= 0 or start % 4 or size <= 0 or start+size > 2**32:
            raise ValueError(f'Invalid receiver extent for {label}')
        if start < end:
            raise ValueError(f'Overlapping receiver extent at {label}')
        end = start+size
        if any(start < va+length and va < end and length for va, length, _ in ranges):
            present.append(label)
    return present


def modeled_spans(queue, queue_size, pool, n, source, output):
    return [(queue-4, queue_size+4, 'queue'), (pool, 56*60, 'surface pool'),
            (source, capacity(n)*32, 'vector'), (output, n*36, 'indices/UV'),
            (0xEC59348, 372*8, 'points'), (0xEB75020, 632*12, 'faces')]


def vector_report(captured, ranges, queue, queue_size):
    sample = receiver_sample(0x1AF850, captured)
    n, source, output = branch_two(unpack('<5I', captured(0x1AFAF0, 20)))
    ret, = unpack('<I', captured(0x1AFB60, 4))
    surface, slot = unpack('<2I', captured(0x1AFB70, 8))
    if not sample or sample[:2] != (2, n) or ret != 0x50ABA9 or slot != 4:
        raise ValueError('December receiver frame differs')
    slots = capacity(n)
    pool = surface-60*slot
    spans = modeled_spans(queue, queue_size, pool, n, source, output)
    present = check_spans(spans, ranges)
    yield (f'Vector branch 2 candidate {source:08X}, {n}/{slots} slots, '
           f'{n*32}/{slots*32} bytes with default growth')
    yield (f'Vector surface {surface:08X}, inferred pool {pool:08X}, '
           f'+34 unknown ({72*n} bytes), +38 {output:08X} ({36*n} bytes)')
    yield (f'Vector six modeled spans disjoint. Dump overlaps: '
           f'{", ".join(present) or "none"}. Assumes fresh loop residues.')


def compare_vector(memory, captured, parser, queue, queue_size, root):
    """Independent check after the queue join. Only read at December anchors."""
    for address, size in ((0x1AFAF0, 20), (0x1AFB60, 4), (0x1AFB70, 8)):
        if memory(address, size) != captured(address, size):
            return 'Vector stack evidence missing or changed, no receiver comparison'
    n, source, output = branch_two(unpack('<5I', captured(0x1AFAF0, 20)))
    surface, slot = unpack('<2I', captured(0x1AFB70, 8))
    pool = surface - 60*slot
    expected = ((parser+0x47268, 2), (parser+0x47298, pool),
                (root+0x210, source), (root+0x214, n), (root+0x218, capacity(n)),
                (root+0x21C, 0), (surface+0x30, n), (surface+0x38, output))
    missing = 0
    for addr, value in expected:
        raw = memory(addr, 4)
        if raw is None:
            missing += 1
        elif unpack('<I', raw)[0] != value:
            return f'Vector prediction differs at {addr:08X}'
    raw = memory(surface+0x34, 4)
    if raw is not None:
        spans = modeled_spans(queue, queue_size, pool, n, source, output)
        try:
            check_spans(spans + [(unpack('<I', raw)[0], 72*n, 'positions')], [])
        except ValueError as exc:
            return f'Vector layout conflict. {exc}'
    if missing or raw is None:
        return f'Vector comparison missing {missing + int(raw is None)} of 9 fields'
    return 'Vector predictions agree and seven modeled spans are disjoint. Contents untested.'
