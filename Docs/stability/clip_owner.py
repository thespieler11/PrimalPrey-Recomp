"""Necessary model and face order conditions for the December 2x gather."""
from clip_gather import CAPACITY, COUNT
from clip_prefix import earlier_connection, ORDINAL

SENT = 628
OMITTED = CAPACITY - SENT
TAIL = SENT - ORDINAL  # includes the failing face
MASK = (1 << (COUNT + 1)) - 1


def skips(groups):
    """Possible counts of omitted faces if each group is indivisible."""
    totals = {0}
    for group in groups:
        totals |= {d+len(group) for d in totals if d+len(group) <= OMITTED}
    return totals


def reachable(models):
    """table[sent][omitted] contains bit v for each possible vertex count.

    Repetition is intentional. We don't have the actual attachment tree.
    """
    steps = {(vertices, faces-drop, drop)
             for (vertices, faces), groups in models.values()
             for drop in skips(groups)}
    table = [[0]*(OMITTED+1) for _ in range(SENT+1)]
    table[0][0] = 1
    for v, f, d in steps:
        if not f and not d:
            # A point-only record can advance the cursor repeatedly in place.
            if v:
                for row in table:
                    for k, bits in enumerate(row):
                        while bits:
                            bits = (bits << v) & MASK
                            row[k] |= bits
            continue
        for s in range(f, SENT+1):
            for k in range(d, OMITTED+1):
                table[s][k] |= (table[s-f][k-d] << v) & MASK
    return table


def positions(groups):
    """Candidate first fault inside this visit, with counts on both sides."""
    total = sum(map(len, groups))
    before = 0
    for i, group in enumerate(groups):
        after = total - before - len(group)
        if group and after < TAIL+OMITTED:
            # Even if every omitted face was later, no earlier entry can fit.
            start = max(0, total - before - TAIL - OMITTED)
            for j in range(start, len(group)):
                ids = group[j]
                if len(set(ids)) != 3:
                    continue
                for left in skips(groups[:i]):
                    sent = before+j-left
                    if sent > ORDINAL:
                        continue
                    # Connections through optional earlier groups are ignored
                    # unless the omission budget forces the group to remain.
                    fixed = [face for g in groups[:i] if len(g) > left for face in g]
                    if earlier_connection(fixed + group[:j+1]):
                        continue
                    for right in skips(groups[i+1:]):
                        remaining = total-before-j-right
                        if left+right <= OMITTED and remaining <= TAIL:
                            yield i, j, ids, sent, remaining, left+right
        before += len(group)


def owners(records, submitted=None):
    """Yield model, group, group ordinal, visit start and feasible vertex bases."""
    models = {name: (size, groups) for name, (size, groups) in records.items()
              if size[0] <= COUNT and size[1] <= CAPACITY}
    table = reachable(models)
    # Suffix with v vertices starts at COUNT-v. Match to prefix end + owner size.
    ends = [[int(f'{bits:0{COUNT+1}b}'[::-1], 2) for bits in row] for row in table[:TAIL]]
    for name, ((v, f), groups) in models.items():
        for i, j, ids, sent, remaining, lost in positions(groups):
            start = ORDINAL - sent
            bases = 0
            for d in range(OMITTED-lost+1):
                suffix = ends[TAIL-remaining][OMITTED-lost-d]
                bases |= table[start][d] & (suffix >> v)
            if submitted is not None:
                base = submitted[0] - ids[0]
                if not 0 <= base <= COUNT-v or tuple(base+x for x in ids) != submitted:
                    continue
                bases &= 1 << base
            if bases:
                yield name, i, j, start, bases


def paired_children(records, submitted=None):
    """Conditional H1 search if the saved root list position is zero.

    Exactly one root and one emitting leaf, with 608 assigned to the leaf.
    Unlike owners(), there can be no other visits before or after this pair.
    """
    roots = {}
    for name, ((v, f), groups) in records.items():
        if v <= COUNT-3 and f <= CAPACITY-TAIL:
            for drop in skips(groups):
                roots.setdefault((v, f, drop), []).append(name)
    for child, ((v, f), groups) in records.items():
        if not (3 <= v <= COUNT and TAIL <= f <= CAPACITY):
            continue
        base = COUNT - v
        for group, ordinal, ids, sent, remaining, lost in positions(groups):
            if remaining != TAIL:
                continue
            triple = tuple(base+x for x in ids)
            if submitted is not None and submitted != triple:
                continue
            for root in roots.get((base, CAPACITY-f, OMITTED-lost), ()):
                yield root, child, group, ordinal, ORDINAL-sent, triple
