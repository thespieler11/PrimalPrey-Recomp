"""Bound the December candidate parent's face normals. Print aggregate results only."""
import argparse
from collections import Counter
from itertools import combinations
import json
from math import hypot
from pathlib import Path
from zipfile import ZipFile

from .clip_projection import f32
from .clip_selection import cross, root_geometry, sub


def separated(left, middle, right, limit, depth=20):
    """Certify a vector quadratic stays outside a closed cube on [0,1].

    All three Bernstein coefficients and the cube radius use the same
    integer scale. Subdivide exactly. False means unresolved, never a hit.
    """
    for a, b, c in zip(left, middle, right):
        if a > limit and b > limit and c > limit:
            return True
        if a < -limit and b < -limit and c < -limit:
            return True
    if not depth:
        return False
    center = tuple(a+2*b+c for a, b, c in zip(left, middle, right))
    if max(map(abs, center)) <= 4*limit:
        return False
    lo = tuple(2*(a+b) for a, b in zip(left, middle))
    hi = tuple(2*(b+c) for b, c in zip(middle, right))
    return (separated(tuple(4*x for x in left), lo, center, 4*limit, depth-1)
            and separated(center, hi, tuple(4*x for x in right), 4*limit, depth-1))


def edge_pair(row, face):
    a, b, c = face
    return sub(row[b], row[a]), sub(row[c], row[b])


def rounded_check(start, end, depth=24):
    """Conservative component intervals for 24-bit nearest rounding."""
    def difference(a, b):
        return f32(a[0]-b[1]), f32(a[1]-b[0])

    def product(a, b):
        values = (a[0]*b[0], a[0]*b[1], a[1]*b[0], a[1]*b[1])
        # Include possible x87 results below the normal binary32 range.
        lo, hi = min(values), max(values)
        return (f32(lo) if abs(lo) >= 2**-126 else -2**-126,
                f32(hi) if abs(hi) >= 2**-126 else 2**-126)

    def check(lo, hi, remaining):
        # Each lerp is monotone, including the intermediate roundings.
        def blend(a, b):
            delta = f32(b-a)
            x, y = f32(a+f32(lo*delta)), f32(a+f32(hi*delta))
            return min(x, y), max(x, y)

        a, b, c = [[blend(x, y) for x, y in zip(p, q)] for p, q in zip(start, end)]
        e = list(map(difference, b, a))
        f = list(map(difference, c, b))
        for i in range(3):
            low, high = difference(product(e[i-2], f[i-1]), product(e[i-1], f[i-2]))
            if low > 2**-50 or high < -2**-50:
                return True
        if not remaining:
            return False
        mid = (lo+hi)/2
        return check(lo, mid, remaining-1) and check(mid, hi, remaining-1)

    return check(0, 1, depth)


def pair_check(edges, scale, triangles):
    # Collapse identical edge pairs, retaining multiplicities. The middle
    # control is (e0 x f1 + e1 x f0)/2. Double all three to stay integral.
    limit = scale*scale >> 16
    counts = Counter(edges)
    normals = {key: tuple(2*x for x in cross(*key)) for key in counts}
    minimum = min(hypot(*n) for n in normals.values())/2
    if any(max(map(abs, n)) <= 2*limit for n in normals.values()):
        raise ValueError('Stored face below the requested margin')
    uncertain = rounded = exact = 0
    for first, second in combinations(counts, 2):
        a, b = first
        c, d = second
        mid = tuple(x+y for x, y in zip(cross(a, d), cross(c, b)))
        controls = normals[first], mid, normals[second]
        if not separated(*controls, 2*limit):
            multiplicity = counts[first]*counts[second]
            uncertain += multiplicity
            if not separated(*controls, 0):
                exact += multiplicity
            # Recheck every translation and both orders. Rounded blends
            # can change under reversal, even for the same ideal edges.
            for i, x in enumerate(edges):
                if x == first:
                    for j, y in enumerate(edges):
                        if y == second:
                            rounded += not rounded_check(triangles[i], triangles[j])
                            rounded += not rounded_check(triangles[j], triangles[i])
    return minimum, uncertain, rounded, exact


def audit(faces, rows):
    # Binary32 coordinates have power-of-two denominators. Use a common
    # lattice with at least 16 fractional bits for exact margin comparisons.
    scale = max(1 << 16, max(x.as_integer_ratio()[1] for r in rows for p in r for x in p))
    if scale > 1 << 48 or any(abs(x) > 3 for row in rows for p in row for x in p):
        raise ValueError('Review source magnitude bound')
    grid = [[tuple(int(x*scale) for x in p) for p in row] for row in rows]
    minimum = float('inf')
    uncertain = rounded = exact = 0
    for face in faces:
        edges = [edge_pair(row, face) for row in grid]
        if any(abs(x)*4 > 5*scale for pair in edges for v in pair for x in v):
            raise ValueError('Review edge magnitude bound')
        triangles = [tuple(row[v] for v in face) for row in rows]
        norm, weak, narrow, unresolved = pair_check(edges, scale, triangles)
        minimum = min(minimum, norm/(scale*scale))
        uncertain += weak
        rounded += narrow
        exact += unresolved
    count = len(faces)*len(rows)
    print(f'Stored faces x frames {count}, minimum cross length {minimum:.10g}')
    print(f'Unordered face/frame pairs {count*(len(rows)-1)//2}, '
          f'unresolved at 2^-16 {uncertain}, at zero {exact}')
    print(f'Ordered 24-bit interval checks {2*uncertain}, unresolved {rounded}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('lab', type=Path)
    lab = parser.parse_args().lab
    with ZipFile(lab/'original.zip') as archive:
        audit(*root_geometry(archive, json.loads((lab/'manifest.json').read_text())))
