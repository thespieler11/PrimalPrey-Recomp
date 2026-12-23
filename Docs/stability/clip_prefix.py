"""Test proposed submitted indices against the order of the December fault.

Read only little-endian 32-bit index triples, starting at triangle zero.
No source model or minidump parsing. No assumption that raw IDs are in range.
"""
import argparse
from collections import defaultdict, deque
from pathlib import Path
from struct import iter_unpack

from clip_gather import COUNT

ORDINAL = 608
REQUIRED = (ORDINAL + 1)*12


def address_id(index):
    """Only 29 bits survive the gather's combined x8 scale on x86."""
    return index % (1 << 29)


def earlier_connection(faces, *, also_below=()):
    """Return a shortest earlier-face chain from a known low X to high X.

    The third final vertex is low. Optional additional low vertices must
    be disjoint from the two high vertices.

    Each step is (source address ID, earlier face ordinal, next address ID).
    None means no contradiction from connectivity alone.
    """
    if not faces or any(len(face) != 3 for face in faces):
        raise ValueError('Expected at least one submitted triangle')
    a, b, c = map(address_id, faces[-1])
    if len({a, b, c}) != 3:
        raise ValueError('Final gather aliases distinct December pairs')
    links = defaultdict(list)
    for ordinal, face in enumerate(faces[:-1]):
        x, y, z = map(address_id, face)
        for u, v in ((x, y), (y, z), (z, x)):
            links[u].append((ordinal, v))
            links[v].append((ordinal, u))
    prev = dict.fromkeys((c, *map(address_id, also_below)))
    if a in prev or b in prev:
        raise ValueError('An address cannot be strictly above and below the X limit')
    queue = deque(prev)
    while queue:
        u = queue.popleft()
        if u in (a, b):
            steps = []
            while prev[u] is not None:
                v, ordinal = prev[u]
                steps.append((v, ordinal, u))
                u = v
            return steps[::-1]
        for ordinal, v in links[u]:
            if v not in prev:
                prev[v] = (u, ordinal)
                queue.append(v)
    return None


def prefix(data):
    if len(data) != REQUIRED:
        raise ValueError(f'Need exactly {REQUIRED} bytes for records 0 through {ORDINAL}')
    return list(iter_unpack('<3i', data))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('records', type=Path, help='Raw submitted records 0..608, no header')
    args = parser.parse_args()
    print('Verified')
    try:
        with args.records.open('rb') as stream:
            faces = prefix(stream.read(REQUIRED + 1))
        print('Proposed signed indices at 608:', faces[-1])
        print('Outside recorded count:', [v for v in faces[-1] if not 0 <= v < COUNT])
        chain = earlier_connection(faces)
    except (OSError, ValueError) as exc:
        result = 1
        print('Not verified')
        print(exc)
    else:
        result = 0
        if chain:
            print('Contradiction under assumptions. At least one earlier face must reach upper.')
            for u, face, v in chain:
                print(f'Address ID {u} linked by face {face} to {v}')
        else:
            print('No earlier connection forces upper under this test.')
        print('Not verified')
        print('Input provenance, vertex data, first bad write or actual execution.')
    print('Assumptions')
    print('December X ordering, stable base, points and nonnegative limit, sequential faces,')
    print('and unreadable ordinal addresses for all earlier upper reads.')
    return result


if __name__ == '__main__':
    raise SystemExit(main())
