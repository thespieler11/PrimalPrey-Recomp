"""Read-only SSMO archive audit against December's 372 point and 632 face capacities."""
import argparse
from collections import Counter
import hashlib
import itertools
import json
from pathlib import Path
import zipfile
import zlib

from ssm_counts import prepare, source
from clip_tuples import reconstruct
from clip_owner import COUNT, ORDINAL, frame_views, owners, paired_children, rejected_previous


def compare(label, counts):
    # Unique multisets of sizes, allowing repeated entries. A size can
    # belong to multiple models. File combinations are not counted.
    sizes = sorted(c for c in counts if c[0] <= 372 and c[1] <= 632)
    print(label)
    for n in range(1, 5):
        matches = with_animal = 0
        for combo in itertools.combinations_with_replacement(sizes, n):
            if sum(v for v, f in combo) == 372 and sum(f for v, f in combo) == 632:
                matches += 1
                with_animal += int(any(counts[c] for c in combo))
                if matches <= 10:
                    print('  Candidate sizes', combo)
        print(f'{n} entries: {matches} size matches, {with_animal} with an animal size')


def mark_bounds(counts, grouped):
    """Check modeled IDs before visibility filtering or tuple deduplication."""
    vertices, faces = counts
    corners = 0
    last = -1
    for group in grouped:
        for triple in group:
            if len(triple) != 3 or any(not 0 <= v < vertices for v in triple):
                raise ValueError('Prepared ID outside modeled prepass flags')
            last = max(last, *triple)
            corners += 3
    if corners != 3*faces:
        raise ValueError('Prepared group and face counts disagree')
    return corners, 4*(last+1), 4*vertices, max((3*len(g) for g in grouped), default=0)


def audit(lab, submitted=None):
    manifest = json.loads((lab/'manifest.json').read_text())
    if not isinstance(manifest, dict):
        raise ValueError('Expected an archive manifest keyed by path')
    header, predicted = {}, {}
    groups = {'animal': [0, 0, 0], 'other': [0, 0, 0]}
    records, masks = {}, {}
    variants = Counter()
    marks = Counter()
    tuples = Counter()
    incomplete = 0
    with zipfile.ZipFile(lab/'original.zip') as archive:
        members = [name for name in manifest if name.lower().endswith('.ssm')]
        if not members:
            raise ValueError('No SSM members in manifest')
        listed = [name for name in archive.namelist() if name.lower().endswith('.ssm')]
        if sorted(listed) != sorted(members):
            raise ValueError('SSM archive and manifest differ or contain duplicate members')
        for name in members:
            data = archive.read(name)
            if hashlib.sha256(data).hexdigest().upper() != manifest[name]:
                raise ValueError('Archive member mismatch')
            try:
                raw, invalid, faces, cursor = source(data)
            except (ValueError, zlib.error) as exc:
                print('Excluded', name, exc)
                incomplete += 1
                continue
            animal = '/animals/' in name.lower()
            header[raw] = header.get(raw, False) or animal
            totals = groups['animal' if animal else 'other']
            totals[0] += 1
            totals[1] += raw[1]
            totals[2] += invalid
            if invalid:
                print('Invalid source indices', name, invalid)
                incomplete += 1
                continue
            try:
                masks[name] = set()
                result, extra, ordered = prepare(data, faces, cursor, hidden_masks=masks[name])
                corners, end, size, max_group = mark_bounds(result, ordered)
                if not extra:
                    rows = list(reconstruct(cursor.data, faces, ordered))
                    flushed = list(reconstruct(cursor.data, faces, ordered, flush=True))
                    tuples['models'] += 1
                    for group, control in zip(rows, flushed):
                        tuples['groups'] += 1
                        tuples['count'] += len(group.tuples)
                        tuples['largest'] = max(tuples['largest'], len(group.tuples))
                        tuples['changed'] += group.indices != control.indices
                        tuples['exact'] += 0 < len(group.tuples) == 3*len(faces)
            except ValueError as exc:
                print('Count prediction excluded', name, exc)
                incomplete += 1
                continue
            records[name] = result, ordered
            marks['corners'] += corners
            marks['generated'] += 3*(result[1]-raw[1])
            marks['last'] += int(end == size and size > 0)
            marks['max_bytes'] = max(size, marks['max_bytes'])
            marks['max_group'] = max(max_group, marks['max_group'])
            variants[(raw != result, extra)] += 1
            predicted[result] = predicted.get(result, False) or animal
    print('Manifest-matched members', len(members), 'incomplete predictions', incomplete)
    print('Parsed models, faces, out-of-range index words', groups)
    print('Modeled members by (totals changed, added PreShell faces)', dict(variants))
    print('Prepared corner IDs within modeled prepass flags', marks['corners'],
          'including generated', marks['generated'], 'models using last slot', marks['last'],
          'largest flag allocation in bytes', marks['max_bytes'],
          'largest group before tuple reuse', marks['max_group'])
    print('Finite UV replay excluding generated models', tuples['models'], 'groups', tuples['groups'],
          'tuples', tuples['count'], 'largest group after reuse', tuples['largest'],
          'groups filling scratch', tuples['exact'], 'index lists changed by flushing subnormals',
          tuples['changed'])
    # Compare with the earlier header-only census in VERTEX_PRODUCER.md.
    # Matching a truncated manifest alone would overstate negative evidence.
    census = (len(members), sum(g[1] for g in groups.values()), *groups['animal'][:2])
    if census != (113, 28162, 29, 18609) or incomplete:
        print('December coverage incomplete or different. Do not use empty lists as exclusions.')
        incomplete = max(1, incomplete)
    else:
        print('December model and face totals match the historical census')
    compare('Original header sizes', header)
    compare('Predicted sizes after vertex merging and PreShell', predicted)
    if submitted is not None and (len(set(submitted)) != 3 or not all(0 <= j < COUNT for j in submitted)):
        print('Index triple contradicts distinct valid December point slots')
        return incomplete
    report_candidates(records, submitted)
    views = frame_views(records, masks)
    restricted = set(records) - {name for name, hidden in views if not hidden}
    print('Models without a frame showing every populated group', len(restricted))
    if restricted:
        print('Additional condition for the following results, one archived frame per visit')
        report_candidates(views, submitted, framed=True)
    else:
        print('One archived frame per visit leaves all reported candidates unchanged')
    return incomplete


def report_candidates(records, submitted, *, framed=False):
    """Unify identities only after checking all requirements in the same frame."""
    def name_of(key):
        return key[0] if framed else key

    def unique(rows):
        return {(name_of(root), name_of(child), *tail) for root, child, *tail in rows}

    possible, boundary = set(), set()
    candidates = {}
    for name, group, ordinal, start, bases in owners(records, submitted):
        name = name_of(name)
        possible.add(name)
        if start == ORDINAL:
            boundary.add(name)
        if submitted is not None or start == ORDINAL:
            key = name, group, ordinal, start
            candidates[key] = candidates.get(key, 0) | bases
    for (name, group, ordinal, start), bases in sorted(candidates.items()):
        print('Candidate', name, 'group', group, 'face in group', ordinal,
              'visit starts at', start, 'first possible vertex base', (bases & -bases).bit_length()-1)
    print('Possible owners under count and whole-group connectivity checks', len(possible))
    print('Of these, possible first emitted face of a visit', len(boundary))
    # If 607 is reconstructed and cannot share the scale, its visit
    # must end on a distinct triple. Do not require exactly two visits.
    separated = set()
    triples = set()
    for name, group, ordinal, _, bases in owners(records, submitted, boundary=True):
        ids = records[name][1][group][ordinal]
        separated.add(name_of(name))
        while bases:
            base = (bases & -bases).bit_length()-1
            triples.add(tuple(base+i for i in ids))
            bases &= bases-1
    print('If 607 and 608 require a visit boundary, possible owners', len(separated),
          'distinct ordered ID predictions', len(triples))
    if len(triples) <= 12:
        for triple in sorted(triples):
            print('Boundary ID prediction for 608', triple)
    all_pairs = set(paired_children(records, submitted))
    # If the current group accounts for the entire emitted child prefix,
    # no earlier group choice can change the final point's occurrence count.
    final_uses = {}
    for row in all_pairs:
        _, child, group, ordinal, start, _ = row
        if start + ordinal == ORDINAL:
            (vertices, _), groups = records[child]
            n = sum(vertices-1 in face for face in groups[group][:ordinal])
            key = name_of(child), group, ordinal, start
            final_uses.setdefault(key, set()).add(n)
    rejected, separate = map(unique, rejected_previous(records, all_pairs))
    pairs = unique(all_pairs)
    print('Conditional two-visit child candidates', len(pairs),
          'with child starting at 608', sum(row[4] == ORDINAL for row in pairs))
    prior = unique(paired_children(records, submitted, prior=True))
    print('If 607 matches the reconstructed polygon, two-visit candidates', len(prior),
          'with child starting at 608', sum(row[4] == ORDINAL for row in prior))
    print('If 607 was rejected in X, two-visit candidates', len(rejected),
          'with distinct final root IDs', len(separate))
    for row in sorted(pairs):
        root, child, group, ordinal, start, triple = row
        print('Possible root', root, 'child', child, 'starts at', start,
              'group', group, 'face in group', ordinal, 'predicted IDs', triple,
              'compatible with reconstructed 607', row in prior,
              'rejected 607 and distinct final root IDs', row in separate)
        key = child, group, ordinal, start
        if key in final_uses:
            print('Earlier child faces containing the final point, possible counts',
                  sorted(final_uses[key]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('lab', type=Path)
    parser.add_argument('--indices', type=int, nargs=3, metavar=('A', 'B', 'C'),
                        help='Optional verified December face 608 IDs in signed decimal gather order')
    args = parser.parse_args()
    print('Verified')
    try:
        failed = bool(audit(args.lab, tuple(args.indices) if args.indices else None))
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as exc:
        print('Incomplete audit', exc)
        failed = True
    print('Not verified')
    if failed:
        print('Incomplete December coverage. No candidate exclusion is warranted.')
    print('Runtime model selection, group filtering, actual dispatch and incident indices.')
    print('Assumptions')
    print('Reviewed SSMO path, finite triples, +94 zero and unchanged flags. Sizes allow repeats.')
    print('Owner search assumes consistent visits and bindings, complete group partitions,')
    print('stable X values and unreadable earlier ordinals. It allows arbitrary repeated models.')
    print('Frame subset assumes intact frame visibility bytes and ordinals. Each visit may')
    print('use any one frame, even if animation playback would never select it.')
    print('Boundary predictions require reconstructed 607 and a new visit at 608,')
    print('with valid unchanged local IDs. Any number of visits is allowed.')
    print('Two-visit subset assumes a current nested conversion and one direct leaf,')
    print('with 608 in the child. Predicted IDs are conditional, never observed values.')
    print('The separate 607 subset assumes the three reported pairs in gather order,')
    print('stable point addresses and an unchanged X limit above 34.')
    print('Rejected 607 assumes an ordinary root. Use distinct final root IDs only if')
    print('the last nonempty polygon belongs to this draw and needs a different scale.')
    raise SystemExit(int(failed))
