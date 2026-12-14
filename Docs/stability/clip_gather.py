"""Bound the December gather from the recorded counts, bases and point words."""
from struct import pack

from clip_replay import POINTS

# VERTEX_PRODUCER.md. Candidate saved allocations, not captured array contents.
POINT_BASE, COUNT = 0x0EC59348, 372
FACE_BASE, CAPACITY = 0x0EB75020, 632


def source_span():
    """Inclusive byte range, allowing any signed 16-bit ID and cursor 0..COUNT."""
    return POINT_BASE - 8*32768, POINT_BASE + 8*(32767 + COUNT) + 7


def conflicts(pair, offset, maximum=125):
    """Minimum mismatched bytes against any array of normal projected dwords.

    Offset is relative to the candidate base. Uncovered bytes are free.
    In little endian the low byte alone can be nonzero for 0..125.
    """
    if not 0 <= maximum <= 255:
        raise ValueError('Expected single-byte coordinate bound')
    raw = pack('<ii', *pair)
    return sum(value > (maximum if i % 4 == 0 else 0)
               for i, value in enumerate(raw, offset) if 0 <= i < COUNT*8)


def max_overlap(pair):
    """Try every byte offset with at least one byte inside the candidate array."""
    length = COUNT*8
    return max((min(start+8, length) - max(start, 0)
                for start in range(-7, length) if conflicts(pair, start) == 0),
               default=0)


def main():
    print('Verified')
    low, high = source_span()
    print(f'Candidate point reads span {low:08X}..{high:08X} inclusive.')
    end = FACE_BASE + CAPACITY*12 - 1
    print(f'Candidate face allocation {FACE_BASE:08X}..{end:08X} inclusive.')
    if not (end < low or FACE_BASE > high):
        raise ValueError('Review allocation overlap')
    # MOVSX at 5127F8 plus the cursor at 512800. The union over every
    # allowed cursor is contiguous, so enumerate distinct resulting IDs.
    third = FACE_BASE + 608*12 + 8
    outcomes = [set() for _ in range(256)]
    for j in range(-32768, 32768+COUNT):
        valid = 0 <= j < COUNT
        if valid != ((j & 0xFFFF) < COUNT):
            raise ValueError('Low word cannot classify all possible emitted IDs')
        outcomes[(j >> 8) & 255].add(valid)
    mixed = [b for b, decisions in enumerate(outcomes) if len(decisions) > 1]
    if mixed != [1] or outcomes[0] != {True} or any(s != {False} for s in outcomes[2:]):
        raise ValueError('Review partial index classification')
    print(f'Third ID at {third:08X}. For an intact emitted ID, inspect {third+1:08X}.')
    print(f'00 in range, 02..FF outside, 01 needs low byte below {COUNT-256:02X} hex.')
    print('All', 65536+COUNT, 'possible emitted values checked. Confirm full ID before any point read.')
    for i, pair in enumerate(POINTS, 1):
        by_phase = [conflicts(pair, phase) for phase in range(4)]
        print(f'Pair {i}, minimum differing bytes by phase {by_phase}, '
              f'maximum compatible overlap {max_overlap(pair)}/8 bytes.')
    print('Not verified')
    print('Live bases, vertex indices, allocation contents, timing and producing record.')
    print('Assumptions')
    print('Signed 16-bit local IDs plus a cursor in 0..372, unchanged gather base and copies.')
    print('Byte comparison assumes an intact array of little-endian dwords in 0..125.')


if __name__ == '__main__':
    main()
