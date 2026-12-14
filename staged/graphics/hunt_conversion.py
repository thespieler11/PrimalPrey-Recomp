"""Predict mode 2 group membership for the three pinned maps, in memory only."""
import argparse
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
from struct import Struct

from hunt_groups import check_conversion, counts, reduce_groups
from hunt_mesh import LAYOUT, TRIANGLE, read_mesh
from hunt_view import verify_image

CORNER = Struct("<ffB")


def layer_records(mesh):
    """Yield file face, layer index, texture and per-corner RGB bytes, alpha, U, V."""
    if not mesh.face_data:
        raise ValueError("need validated face payload")
    data = mesh.face_data
    p = 4
    for face, ids in enumerate(mesh.layers):
        rgb = [data[p+10+7*j:p+13+7*j] for j in range(3)]
        p += TRIANGLE.size
        for layer, texture in enumerate(ids):
            p += 2
            triangle = []
            for j in range(3):
                u, v, alpha = CORNER.unpack_from(data, p)
                if not isfinite(u) or not isfinite(v):
                    raise ValueError("nonfinite UV")
                triangle.append((rgb[j], alpha, u, v))
                p += CORNER.size
            yield face, layer, texture, tuple(triangle)
    if p != len(data)-1:
        raise ValueError("layer walk out of sync")


def intermediates(mesh):
    """Enumerate validated type 23 records in face then layer order."""
    vertices = {}
    for face, layer, texture, corners in layer_records(mesh):
        triangle = []
        for index, attributes in zip(mesh.faces[face], corners, strict=True):
            key = (mesh.vertices[index], *attributes)
            triangle.append(vertices.setdefault(key, len(vertices)))
        yield (mesh.face_codes[face], layer == 0, texture), tuple(triangle)


def adjacency(records):
    """Encode a neighbor as 3*record+edge. Keep the first owner on repeated hits."""
    owners = {}
    links = [[-1]*3 for _ in records]
    extra = 0
    for i, ((_, _, texture), tri) in enumerate(records):
        if len(tri) != 3:
            raise ValueError("expected triangle")
        for slot, a in enumerate(tri):
            b = tri[(slot+1) % 3]
            key = (min(a, b), max(a, b), texture)
            here = 3*i+slot
            other = owners.setdefault(key, here)
            if other != here:
                first, edge = divmod(other, 3)
                extra += links[first][edge] != -1
                links[first][edge] = here
                links[i][slot] = other
    # The gallery contains a collapsed triangle with only self-neighbors.
    # Its seed is already assigned when the walk sees those edges. A self-link
    # reached from another seed would require modeling delayed assignment.
    for i, (_, tri) in enumerate(records):
        if len(set(tri)) < 3 and any(x >= 0 and x//3 != i for x in links[i]):
            raise ValueError("connected degenerate triangle")
    return links, extra


def partition(records, links):
    """Three walks of up to four neighbors from the first unclaimed record."""
    mapping = [-1]*len(records)
    groups = []
    for seed, (key, _) in enumerate(records):
        if mapping[seed] != -1:
            continue
        mapping[seed] = len(groups)
        members = [seed]
        for arm in range(3):
            current, edge = seed, arm
            for _ in range(4):
                for offset in range(3):
                    link = links[current][(edge+offset) % 3]
                    if link < 0:
                        continue
                    other, back = divmod(link, 3)
                    if mapping[other] == -1 and records[other][0] == key:
                        mapping[other] = len(groups)
                        members.append(other)
                        current, edge = other, back
                        break
                else:
                    break
        groups.append(tuple(members))
    return mapping, groups


@dataclass(frozen=True)
class Conversion:
    faces: tuple  # group IDs per face, in layer order
    cells: tuple  # two filtered lists per cell
    sizes: tuple  # unique corners and triangles per group
    extra_edges: int
    collapsed: int


def convert(mesh):
    counts(mesh)
    records = list(intermediates(mesh))
    links, extra = adjacency(records)
    mapping, groups = partition(records, links)
    if sorted(i for group in groups for i in group) != list(range(len(records))):
        raise ValueError("layer partition incomplete or repeated")
    sizes = []
    for number, group in enumerate(groups):
        if any(mapping[i] != number or records[i][0] != records[group[0]][0] for i in group):
            raise ValueError("inconsistent group membership")
        vertices = {v for i in group for v in records[i][1]}
        if len(group) > 13 or len(vertices) > len(group)+2:
            raise ValueError("unexpected group extent")
        sizes.append((len(vertices), len(group)))
    faces = []
    start = 0
    for layers in mesh.layers:
        end = start+len(layers)
        faces.append(tuple(mapping[start:end]))
        start = end
    if start != len(records):
        raise ValueError("unmapped layers")
    cells = tuple(reduce_groups(faces[i] for i in cell) for cell in mesh.cells)
    collapsed = sum(len(set(tri)) < 3 for _, tri in records)
    return Conversion(tuple(faces), cells, tuple(sizes), extra, collapsed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    check_conversion(verify_image(args.image))
    for name in LAYOUT:
        result = convert(read_mesh(args.image.parent/"Home"/"maps"/name, keep_face_data=True))
        rows = [tuple(map(len, pair)) for pair in result.cells]
        print(name, "modeled groups", len(result.sizes), "extra edge hits", result.extra_edges,
              "collapsed", result.collapsed)
        print("local vertices / triangles", tuple(map(sum, zip(*result.sizes))),
              "peak", tuple(map(max, zip(*result.sizes))))
        print("first / later cell references", tuple(map(sum, zip(*rows))),
              "peak", tuple(map(max, zip(*rows))), "peak total", max(map(sum, rows)))


if __name__ == "__main__":
    main()
