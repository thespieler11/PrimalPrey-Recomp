"""Conditional December group reconstruction. No process or asset writes."""
from dataclasses import dataclass
from math import isfinite
from struct import pack, unpack_from


@dataclass
class Group:
    faces: list
    indices: list
    tuples: list

    def buffers(self):
        return (pack(f'<{len(self.indices)}H', *self.indices),
                b''.join(pack('<iff', *row) for row in self.tuples))


def reconstruct(payload, faces, groups, *, flush=False):
    """Replay the finite (ID, u, v) comparisons using the first equal tuple.

    The grouped IDs have already been remapped. Float offsets refer to the
    original face records. Refuse extra groups without known float provenance.
    """
    if len(payload) < len(faces)*36 or len(faces) > 32767:
        raise ValueError('Review tuple face storage')
    owners = [[] for _ in groups]
    for f, face in enumerate(faces):
        if not 0 <= face[3] < len(groups):
            raise ValueError('Invalid tuple group')
        owners[face[3]].append(f)
    for ordinals, triples in zip(owners, groups):
        if len(ordinals) != len(triples):
            raise ValueError('Tuple replay needs unchanged group membership')
        seen, indices = {}, []
        for f, triangle in zip(ordinals, triples):
            if len(triangle) != 3:
                raise ValueError('Expected three tuple indices')
            for k, vertex in enumerate(triangle):
                u, v = unpack_from('<ff', payload, 36*f+8+8*k)
                if not isfinite(u) or not isfinite(v) or not 0 <= vertex < 32767:
                    raise ValueError('Unreviewed tuple operand')
                if flush:
                    u, v = (0.0 if abs(x) < 2**-126 else x for x in (u, v))
                key = vertex, u, v
                indices.append(seen.setdefault(key, len(seen)))
        if len(seen) > 32767 or 12*len(seen) > 36*len(faces):
            raise ValueError('Review tuple count or temporary capacity')
        yield Group(ordinals, indices, list(seen))


def occurrences(dump, ranges, needle, alignment):
    """Count distinct aligned virtual starts wholly inside one captured range."""
    if not needle:
        raise ValueError('Empty tuple signature')
    found = set()
    for va, size, offset in ranges:
        end = offset+size
        pos = dump.find(needle, offset, end)
        while pos != -1:
            address = va+pos-offset
            if address % alignment == 0:
                found.add(address)
            pos = dump.find(needle, pos+1, end)
    return len(found)


def compare_points(indices, pairs, observed):
    """Counterfactual only. Do not index a point outside the child's range."""
    if len(indices) != 3 or len(observed) != 3 or any(not 0 <= i < len(pairs) for i in indices):
        raise ValueError('Invalid tuple substitution')
    matches = sum(pairs[i] == p for i, p in zip(indices, observed))
    alternatives = [[i for i, pair in enumerate(pairs) if pair == p] for p in observed]
    return matches, alternatives


def scratch_prefix(rows):
    """Each group reuses the same start. Leave the untouched tail unknown."""
    prefix = bytearray()
    for row in rows:
        _, data = row.buffers()
        prefix[:len(data)] = data
    return prefix


def reuse_report(archive, manifest):
    """Model only fully written bytes. Never inspect the process heap."""
    from .clip_history import STRIDE, X_RANGE, Y_RANGE
    from .ssm_counts import prepare, source
    from hashlib import sha256

    def matches(buf, pos):
        y, x = unpack_from('<II', buf, pos)
        return Y_RANGE[0] <= y <= Y_RANGE[1] and X_RANGE[0] <= x <= X_RANGE[1]

    models = large = slot_checks = slot_hits = 0
    totals = [0, 0, 0]
    hits = [0, 0, 0]
    for name, digest in manifest.items():
        if not name.lower().endswith('.ssm'):
            continue
        data = archive.read(name)
        if sha256(data).hexdigest() != digest.lower():
            raise ValueError('Tuple archive digest mismatch')
        _, invalid, faces, cursor = source(data)
        _, extra, groups = prepare(data, faces, cursor)
        if invalid or extra:
            raise ValueError('Review tuple source before reuse test')
        models += 1
        rows = list(reconstruct(cursor.data, faces, groups))
        prefix = scratch_prefix(rows)
        for row in rows:
            for k, buf in enumerate(row.buffers()):
                for pos in range(0, len(buf)-7, 4):
                    totals[k] += 1
                    hits[k] += matches(buf, pos)
        for pos in range(0, len(prefix)-7, 4):
            totals[2] += 1
            hits[2] += matches(prefix, pos)
        if 36*len(faces) >= 4+80*STRIDE:
            large += 1
            for slot in (1, 2, 3, 5):
                pos = 4+slot*STRIDE+0x228
                if pos+8 <= len(prefix):
                    slot_checks += 1
                    slot_hits += matches(prefix, pos)
    yield (f'Tuple reuse {models} models, aligned +20/+1C/scratch pairs {totals}, '
           f'fitted Y then X hits {hits}')
    yield (f'Tuple scratch requests at least queue size {large}, same-base slot pairs '
           f'within written prefix {slot_checks}, hits {slot_hits}. Actual reuse unknown.')


def tuple_report(archive, manifest, dump, ranges, pairs, observed):
    from .clip_selection import MEMBER, ROOT_MEMBER, verified_member
    from .ssm_counts import prepare, source

    for name, digest, selected, q in (('root', ROOT_MEMBER, 3, 79), ('child', MEMBER, 1, 16)):
        data = verified_member(archive, manifest, digest)
        counts, invalid, faces, cursor = source(data)
        sizes, extra, groups = prepare(data, faces, cursor)
        if invalid or extra or sizes[1] != counts[1]:
            raise ValueError('Review tuple candidate preparation')
        records = list(reconstruct(cursor.data, faces, groups))
        group = records[selected]
        words, rows = group.buffers()
        t = group.indices[3*q:3*q+3]
        local = tuple(group.tuples[i][0] for i in t)
        if local != groups[selected][q]:
            raise ValueError('Tuple and face ID predictions disagree')
        yield (f'Tuple {name} scratch {36*len(faces)} bytes, group tuple counts '
               f'{[len(g.tuples) for g in records]}, group {selected} +20/+1C bytes '
               f'{len(words)}/{len(rows)}')
        yield (f'Tuple {name} group face {q}, file face {group.faces[q]}, '
               f'tuple indices {t}, local IDs {local}')
        yield (f'Tuple {name} whole-array matches within single dump ranges '
               f'+20 {occurrences(dump, ranges, words, 2)}, +1C {occurrences(dump, ranges, rows, 4)}')
        if name == 'child':
            again = group.indices[3*(q+1):3*(q+2)]
            earlier = {group.tuples[i][0] for i in group.indices[:3*q]}
            if set(local) & earlier or tuple(341+i for i in local) != (357, 358, 359):
                raise ValueError('Review first child use or point cursor')
            yield (f'Tuple first use of all three point IDs at 608. At 609 indices {again}, '
                   f'local IDs {tuple(group.tuples[i][0] for i in again)}')
            matches, alternatives = compare_points(t, pairs, observed)
            yield (f'Tuple indices as point IDs match {matches}/3 ordered pairs. '
                   f'All matching local point IDs per corner {alternatives}')
    yield 'Tuple predictions assume file group order, unchanged finite UVs and the fitted two visits.'
