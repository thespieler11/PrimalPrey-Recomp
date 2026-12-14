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


def frame_views(records, masks):
    """Keep one possible current frame per visit. Preserve prepared counts.

    Emptying hidden groups keeps original group numbers, with their faces
    charged as mandatory omissions. A less restrictive frame permits every
    subset of a more restrictive one, since other gates can still fail.
    """
    views = {}
    for name, (size, groups) in records.items():
        nonempty = {i for i, group in enumerate(groups) if group}
        kept = []
        for hidden in sorted({m & nonempty for m in masks[name]}, key=len):
            if sum(len(groups[i]) for i in hidden) > OMITTED or any(h <= hidden for h in kept):
                continue
            kept.append(hidden)
            visible = [() if i in hidden else g for i, g in enumerate(groups)]
            views[name, hidden] = size, visible
    return views


def mandatory(faces, groups):
    """Count faces that cannot be selected in this frame."""
    hidden = faces - sum(map(len, groups))
    if hidden < 0:
        raise ValueError('Group lists exceed prepared face count')
    return hidden


def omissions(faces, groups):
    hidden = mandatory(faces, groups)
    return {hidden+d for d in skips(groups) if hidden+d <= OMITTED}


def reachable(models):
    """table[sent][omitted] contains bit v for each possible vertex count.

    Repetition is intentional. We don't have the actual attachment tree.
    """
    steps = {(vertices, faces-drop, drop)
             for (vertices, faces), groups in models.values()
             for drop in omissions(faces, groups)}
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


def prefix_possible(groups, current, budget, *, also_below=()):
    """Can whole earlier groups be dropped to separate the final corners?

    current ends at the candidate fault and is mandatory. Every surviving
    contradiction supplies a path. At least one group on it has to go.
    """
    seen = set()

    def search(removed, left):
        if removed in seen:
            return False
        seen.add(removed)
        earlier = [(i, group) for i, group in enumerate(groups) if i not in removed]
        if left not in skips(group for _, group in earlier):
            return False
        # An unbreakable path rules out every remaining choice at once.
        fixed = [f for _, group in earlier if len(group) > left for f in group]
        if earlier_connection(fixed + current, also_below=also_below):
            return False
        if left == 0:
            return True
        optional = [(i, f) for i, group in earlier if len(group) <= left for f in group]
        chain = earlier_connection([f for _, f in optional] + fixed + current, also_below=also_below)
        if chain is None:
            # Deleting more edges cannot reconnect the separated corners.
            return True
        choices = {optional[k][0] for _, k, _ in chain if k < len(optional)}
        return any(search(removed | {i}, left-len(groups[i])) for i in choices)

    return search(frozenset(), budget)


def last_groups(groups, budget):
    """Force a final emitted group with a distinct last triple, omitting its suffix."""
    for i in reversed(range(len(groups))):
        group = groups[i]
        if not group:
            continue
        if len(set(group[-1])) == 3 and budget in skips(groups[:i]):
            yield i, budget
        budget -= len(group)
        if budget < 0:
            break


def with_previous(groups, current, budget):
    """Require the three distinct low-X vertices reconstructed for face 607.

    At a visit boundary the preceding record is checked separately.
    """
    if len(current) == 1:
        if sum(map(len, groups)) == budget:
            return True
        return any(with_previous(groups[:i], groups[i] + current, left)
                   for i, left in last_groups(groups, budget))
    previous = current[-2]
    return (len(set(previous)) == 3 and set(previous).isdisjoint(current[-1])
            and prefix_possible(groups, current, budget, also_below=previous))


def positions(groups, *, prior=False, hidden=0):
    """Candidate first fault inside this visit, with counts on both sides."""
    check = with_previous if prior else prefix_possible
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
                    if not check(groups[:i], group[:j+1], left):
                        continue
                    for right in skips(groups[i+1:]):
                        remaining = total-before-j-right
                        lost = hidden+left+right
                        if lost <= OMITTED and remaining <= TAIL:
                            yield i, j, ids, sent, remaining, lost
        before += len(group)


def boundary_prefix(models, table):
    """Point totals for 608 faces ending in a distinct triple at 607.

    A visit emitting zero faces can be moved before the final emitting
    visit without changing the point cursor at 608 in this relaxed search.
    """
    allowed = [0]*(OMITTED+1)
    for (v, f), groups in models.values():
        hidden = mandatory(f, groups)
        for drop in omissions(f, groups):
            sent = f-drop
            if not 1 <= sent <= ORDINAL or not any(last_groups(groups, drop-hidden)):
                continue
            for total in range(drop, OMITTED+1):
                allowed[total] |= (table[ORDINAL-sent][total-drop] << v) & MASK
    return allowed


def owners(records, submitted=None, *, boundary=False):
    """Yield model, group, group ordinal, visit start and feasible vertex bases."""
    models = {name: (size, groups) for name, (size, groups) in records.items()
              if size[0] <= COUNT and size[1] <= CAPACITY}
    table = reachable(models)
    if boundary:
        # This changes only the prefix row. Suffixes have at most 19 faces.
        table[ORDINAL] = boundary_prefix(models, table)
    # Suffix with v vertices starts at COUNT-v. Match to prefix end + owner size.
    ends = [[int(f'{bits:0{COUNT+1}b}'[::-1], 2) for bits in row] for row in table[:TAIL]]
    for name, ((v, f), groups) in models.items():
        if boundary and f > TAIL+OMITTED:
            continue
        for i, j, ids, sent, remaining, lost in positions(groups, hidden=mandatory(f, groups)):
            if boundary and sent:
                continue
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


def paired_children(records, submitted=None, *, prior=False):
    """Conditional H1 search if the saved root list position is zero.

    Exactly one root and one emitting leaf, with 608 assigned to the leaf.
    Unlike owners(), there can be no other visits before or after this pair.
    """
    roots = {}
    for name, ((v, f), groups) in records.items():
        if v <= COUNT-3 and f <= CAPACITY-TAIL:
            for drop in omissions(f, groups):
                roots.setdefault((v, f, drop), []).append(name)
    for child, ((v, f), groups) in records.items():
        if not (3 <= v <= COUNT and TAIL <= f <= CAPACITY):
            continue
        base = COUNT - v
        options = positions(groups, prior=prior, hidden=mandatory(f, groups))
        for group, ordinal, ids, sent, remaining, lost in options:
            if remaining != TAIL:
                continue
            triple = tuple(base+x for x in ids)
            if submitted is not None and submitted != triple:
                continue
            for root in roots.get((base, CAPACITY-f, OMITTED-lost), ()):
                if prior and sent == 0:
                    # Separate point ranges, so no shared address is possible.
                    (_, total), root_groups = records[root]
                    optional = OMITTED-lost-mandatory(total, root_groups)
                    if not any(last_groups(root_groups, optional)):
                        continue
                yield root, child, group, ordinal, ORDINAL-sent, triple


def rejected_previous(records, pairs):
    """Return two nested subsets of existing two-visit candidates.

    An ordinary root cannot be rejected in X. If the last nonempty
    polygon needs a different scale from 608, only the root can supply
    it. Its final submitted face must have three distinct vertices.
    """
    rejected = set()
    separate = set()
    for row in pairs:
        root, _, _, _, start, _ = row
        if start >= ORDINAL:
            continue
        rejected.add(row)
        (_, faces), groups = records[root]
        optional = faces-start-mandatory(faces, groups)
        if start > 0 and any(last_groups(groups, optional)):
            separate.add(row)
    return rejected, separate
