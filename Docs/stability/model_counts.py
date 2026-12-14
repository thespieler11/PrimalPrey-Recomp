"""Read-only SSMO archive audit against December's 372 point and 632 face capacities."""
import argparse
from collections import Counter
import hashlib
import itertools
import json
from pathlib import Path
import zipfile
import zlib

from ssm_counts import predict, source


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


def audit(lab):
    manifest = json.loads((lab/'manifest.json').read_text())
    header, predicted = {}, {}
    groups = {'animal': [0, 0, 0], 'other': [0, 0, 0]}
    variants = Counter()
    incomplete = 0
    with zipfile.ZipFile(lab/'original.zip') as archive:
        members = [name for name in manifest if name.lower().endswith('.ssm')]
        if not members:
            raise ValueError('No SSM members in manifest')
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
                result, extra = predict(data, faces, cursor)
            except ValueError as exc:
                print('Count prediction excluded', name, exc)
                incomplete += 1
                continue
            variants[(raw != result, extra)] += 1
            predicted[result] = predicted.get(result, False) or animal
    print('Manifest-matched members', len(members), 'incomplete predictions', incomplete)
    print('Parsed models, faces, out-of-range index words', groups)
    print('Modeled members by (totals changed, added PreShell faces)', dict(variants))
    compare('Original header sizes', header)
    compare('Predicted sizes after vertex merging and PreShell', predicted)
    return incomplete


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('lab', type=Path)
    args = parser.parse_args()
    print('Verified')
    try:
        failed = bool(audit(args.lab))
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as exc:
        print('Incomplete audit', exc)
        failed = True
    print('Not verified')
    print('Runtime model selection, group filtering, actual dispatch and incident indices.')
    print('Assumptions')
    print('Reviewed SSMO path, finite triples, +94 zero and unchanged flags. Sizes allow repeats.')
    raise SystemExit(int(failed))
