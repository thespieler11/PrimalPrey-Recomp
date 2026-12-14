"""Read-only December queue checks. No pointer read from a queue is followed."""
from struct import iter_unpack, pack, unpack

from .clip_axis import dimension_interval
from .clip_vector import compare_vector, vector_report


BASE = 0x0E8B7014
PARSER = 0x0F680048
STRIDE = 0x230
ROOT = 4
COUNT = 6
STATUS = 0x0E8C4774
X_RANGE = dimension_interval(1599101824)
Y_RANGE = dimension_interval(1280791424)


def census(dump, ranges):
    """Count aligned pointer-shaped words, without treating them as pointers."""
    start, end = BASE-4, BASE+80*STRIDE
    covered = []
    matches = set()
    for va, size, pos in ranges:
        lo, hi = max(va, start), min(va+size, end)
        if lo < hi:
            covered.append((lo, hi))
        skip = -va % 4
        n = (size-skip)//4
        if n <= 0:
            continue
        view = memoryview(dump)[pos+skip:pos+skip+4*n]
        for i, (value,) in enumerate(iter_unpack('<I', view)):
            if start <= value < end:
                matches.add((va+skip+4*i, value))
    total = 0
    cursor = start
    for lo, hi in sorted(covered):
        total += max(0, hi-max(lo, cursor))
        cursor = max(cursor, hi)
    active = [(value-BASE)//STRIDE for _, value in matches
              if BASE <= value < BASE+COUNT*STRIDE]
    return total, len(matches), len(active), active.count(ROOT)


def original_report(dump, ranges, captured, shadow_slots):
    def word(address):
        return unpack('<I', captured(address, 4))[0]

    slots = shadow_slots(0x1AF850, word(0x1AFB08), word(0x1AF86C), word)
    if (slots.get('candidate record base') != BASE or slots.get('candidate queue count') != COUNT
            or slots.get('root ordinal') != ROOT or slots.get('candidate last requester') != ROOT
            or slots.get('surface slot') != 4 or slots.get('candidate table size') != 64
            or slots.get('candidate child list position') != 0
            or word(0x1AF810) != PARSER or word(0x1AFC98) != PARSER or word(0x1AFBA0) != STATUS
            or unpack('<3I', captured(0x5FCE24, 12)) != (64, 32, 16)):
        raise ValueError('December queue anchors differ')
    covered, hits, active, root = census(dump, ranges)
    yield f'Queue allocation coverage including prefix {covered}/{80*STRIDE+4} bytes'
    yield (f'Queue aligned values in allocation range {hits}, in active six {active}, '
           f'in root {root}, in other active records {active-root}')
    yield (f'Queue saved status pointer {STATUS:08X}, expected root +0C for types 0/1 '
           f'{STATUS-0x5C:08X}. Type 2 uses +8C directly.')
    yield 'Queue anchors cannot identify a child. Aligned values can be coincidences.'
    yield from vector_report(captured, ranges, BASE, 80*STRIDE)


def slot_result(marker, y, x):
    """Assume stable resolution and the fitted pose's particular scale pair."""
    if marker is not None and marker != -2:
        return 'missing resolved-child marker'
    if x is not None and x == y and x in (16, 32, 64):
        return 'ordinary equal sizes, outside pose'
    if ((x is not None and not X_RANGE[0] <= x <= X_RANGE[1])
            or (y is not None and not Y_RANGE[0] <= y <= Y_RANGE[1])):
        return 'outside pose ranges'
    if None in (marker, x, y):
        return 'incomplete'
    return 'marker and both pose ranges match'


def compare_queue(memory, captured):
    """Optional second dump. Check fixed join anchors before comparing any child."""
    if (memory(0x115A134C, 16) != pack('<4I', 0xEC59348, 372, 0xEB75020, 628)
            or memory(0xEB75020+608*12, 12) != pack('<3i', 357, 358, 359)
            or memory(0xEC59348+357*8, 24) != captured(0x1AF818, 24)):
        return ['Queue pose binding, IDs or point copies unconfirmed, no slot comparison']
    for address, size in ((0x1AFB08, 16), (0x1AFB78, 0x34), (0x1AFC98, 4)):
        value = memory(address, size)
        if value is None or value != captured(address, size):
            return ['Queue stack join missing or changed, no slot comparison']

    def scalar(address, fmt='I'):
        raw = memory(address, 2 if fmt == 'H' else 4)
        return None if raw is None else unpack('<'+fmt, raw)[0]

    r = BASE+ROOT*STRIDE
    checks = ((PARSER+0x47294, BASE), (PARSER+0x47330, COUNT), (BASE-4, 80),
              (r+0x70, 1), (r+0x80, 1), (r+0x84, 1), (r+0x94, 4),
              (r+0x228, 64), (r+0x22C, 64))
    kind = scalar(r+0x10, 'H')
    if kind in (0, 1):
        checks += ((r+0x0C, STATUS-0x5C),)
    elif kind == 2:
        checks += ((r+0x8C, STATUS),)
    elif kind is not None:
        return ['Queue root type outside reviewed cases, no slot comparison']
    else:
        return ['Queue root type missing, no slot comparison']
    for address, expected in checks:
        observed = scalar(address)
        if observed is None:
            return ['Queue join incomplete, no slot comparison']
        if observed != expected:
            return [f'Queue join differs at {address:08X}, no slot comparison']
    # The status is a saved stack argument, independently pinned above.
    if scalar(STATUS, 'H') not in (None, 0xFFFF):
        return ['Queue root status changed during draw, no slot comparison']
    # The last requester was root 4. Slot 5 still ran the resolver reset.
    last = r+STRIDE
    requests = scalar(last+0x70, 'i')
    if ((requests is not None and requests > 0)
            or any(scalar(last+k) not in (None, 0) for k in (0x7C, 0x80, 0x84))):
        return ['Queue slot 5 conflicts with last requester or reset, no slot comparison']
    result = ['Queue parser, cookie, root, status address and one-request shape agree']
    result.append(compare_vector(memory, captured, PARSER, BASE, 80*STRIDE, r))
    root_cursor = scalar(r+0x98)
    keys = [scalar(BASE+i*STRIDE+0x6C) for i in range(COUNT)]
    for i in (1, 2, 3, 5):
        record = BASE+i*STRIDE
        if keys[i] is not None and keys[i] in keys[:i]:
            result.append(f'Queue candidate {i}: earlier equal key wins')
            continue
        state = slot_result(*(scalar(record+k, 'i') for k in (0x94, 0x228, 0x22C)))
        result.append(f'Queue candidate {i}: {state}')
        if None in keys[:i+1]:
            result.append(f'Queue key order unverified for candidate {i}')
        if i == 5:
            cursor = scalar(record+0x98)
            if None not in (cursor, root_cursor):
                result.append(f'Queue slot 5 minus root cursor fits direct append: '
                              f'{cursor-root_cursor in (341, 682)}')
    result.append('A match does not prove which child the root list selected or a first write.')
    return result
