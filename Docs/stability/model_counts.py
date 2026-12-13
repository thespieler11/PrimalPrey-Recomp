"""Read-only checks of a hypothesized SSM face layout against December counts."""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import struct
import zipfile


def audit(lab):
    manifest = json.loads((lab/'manifest.json').read_text())
    counts = set()
    animals = set()
    groups = {'animal': [0, 0, 0], 'other': [0, 0, 0]}
    with zipfile.ZipFile(lab/'original.zip') as archive:
        members = [name for name in manifest if name.lower().endswith('.ssm')]
        for name in members:
            data = archive.read(name)
            if hashlib.sha256(data).hexdigest().upper() != manifest[name]:
                raise ValueError('Archive member mismatch')
            vertices, faces = struct.unpack_from('<HH', data, 8)
            if data[:4] != b'SSMO' or len(data) < 22 + faces*36:
                raise ValueError('Review assumed model layout')
            counts.add((vertices, faces))
            animal = '/animals/' in name.lower()
            if animal:
                animals.add((vertices, faces))
            totals = groups['animal' if animal else 'other']
            totals[0] += 1
            totals[1] += faces
            for i in range(faces):
                indices = struct.unpack_from('<3h', data, 22 + i*36)
                totals[2] += sum(v < 0 or v >= vertices for v in indices)
    print('Models, hypothesized faces, out-of-range index words:', groups)
    # Use capacities, not the count after face filtering. Count unique
    # multisets of sizes, not combinations of filenames or valid scenes.
    sizes = sorted(c for c in counts if c[0] <= 372 and c[1] <= 632)
    for n in range(1, 5):
        matches = with_animal = 0
        for combo in itertools.combinations_with_replacement(sizes, n):
            if sum(v for v, f in combo) == 372 and sum(f for v, f in combo) == 632:
                matches += 1
                with_animal += int(any(c in animals for c in combo))
        print(f'{n} entries: {matches} size matches, {with_animal} with an animal size')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('lab', type=Path)
    audit(parser.parse_args().lab)
