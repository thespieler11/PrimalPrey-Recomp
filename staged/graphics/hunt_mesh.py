"""Inspect only the pinned local SMAP 02 02 geometry. No export or game writes."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from math import isfinite
from pathlib import Path
from struct import Struct

from hunt_setup import HEADER, map_geometry
from hunt_view import tiles

# The loader handles some block lengths specially. Begin at verified type 16
# offsets for these exact files, never by scanning arbitrary payloads for markers.
LAYOUT = {
    "cretaceous13.zon": ("cd981c0c8bbc2889be828ef3bd02be2eb6b406879ba5267c52343a3fa1ec2ed6", 36586),
    "cretaceous24.zon": ("2f6dbd1de74a7cf650759e39235aca12598c77047dc966b9d21c2d0cafbe48fa", 36598),
    "trophy_gallery.ZON": ("2deb9354265c622469d9b511e64adeb1bfcc891e198fdf28c6538d9d047c9296", 11928),
}
BLOCK, DWORD, WORD = Struct("<BBI"), Struct("<I"), Struct("<H")
VERTEX, TRIANGLE = Struct("<6f"), Struct("<2xII3xI3xI3xB")


@dataclass(frozen=True)
class Mesh:
    size: tuple
    step: float
    vertices: tuple
    faces: tuple
    cells: tuple

    def points(self, face):
        return tuple(self.vertices[i][:3] for i in self.faces[face])

    def links(self):
        """Return sets of row-major grid IDs, indexed by triangle."""
        result = [set() for _ in self.faces]
        for cell, faces in enumerate(self.cells):
            for face in faces:
                result[face].add(cell)
        return result

    def verify(self):
        links = self.links()
        for i, expected in enumerate(links):
            poly = [(x/self.step, z/self.step) for x, _, z in self.points(i)]
            overlap = tiles(poly, *self.size, (0., 0.), 0)
            if overlap != expected:
                raise ValueError(f"cell overlap mismatch for triangle {i}")
        return links


def read_cells(data, size):
    width, height = size
    cells = [None]*(width*height)
    if len(data) < 4 or DWORD.unpack_from(data)[0] != len(cells):
        raise ValueError("wrong cell count")
    offset = 4
    for x in range(width):
        for z in range(height):
            if offset+2 > len(data):
                raise ValueError("missing cell count")
            count, = WORD.unpack_from(data, offset)
            offset += 2
            end = offset+count*4
            if end > len(data):
                raise ValueError("short cell list")
            ids = tuple(i for i, in DWORD.iter_unpack(data[offset:end]))
            if len(set(ids)) != len(ids):
                raise ValueError("duplicate face in cell")
            cells[z*width+x] = ids
            offset = end
    if offset != len(data):
        raise ValueError("unexpected bytes after cell lists")
    return tuple(cells)


def read_faces(data, vertices):
    if len(data) < 4:
        raise ValueError("missing face count")
    count, = DWORD.unpack_from(data)
    faces = []
    offset = 4
    for _ in range(count):
        if offset+TRIANGLE.size > len(data):
            raise ValueError("short face record")
        corners, i, j, k, layers = TRIANGLE.unpack_from(data, offset)
        if corners != 3 or max(i, j, k) >= vertices or len({i, j, k}) != 3:
            raise ValueError("unexpected face or vertex index")
        faces.append((i, j, k))
        offset += TRIANGLE.size+layers*(2+3*9)
        if offset > len(data):
            raise ValueError("short layer records")
    if data[offset:] != b"\x02":
        raise ValueError("unexpected map trailer")
    return tuple(faces)


def read_mesh(path):
    key = path.name
    raw = path.read_bytes()
    if key not in LAYOUT or sha256(raw).hexdigest() != LAYOUT[key][0]:
        raise ValueError("unknown map, refusing fixed offsets")
    data = memoryview(raw)
    size, step, origin, _ = map_geometry(data[:HEADER.size], 1.)
    if origin != (0., 0., 0.):
        raise ValueError("unexpected origin")
    pos = LAYOUT[key][1]
    sections = {}
    for expected in (16, 18, 20, 21, 22, 23):
        kind, version, length = BLOCK.unpack_from(data, pos)
        if kind != expected or version != 0:
            raise ValueError("unexpected section")
        pos += BLOCK.size
        if kind == 22:
            if length or DWORD.unpack_from(data, pos)[0]:
                raise ValueError("unsupported type 22 data")
            pos += 4
        elif kind == 23:
            # The recorded size exceeds the remaining bytes in all three maps.
            # Follow the per-face counts and validate the terminal byte instead.
            sections[kind] = data[pos:]
        else:
            if pos+length > len(data):
                raise ValueError("short section")
            sections[kind] = data[pos:pos+length]
            pos += length
    count, = DWORD.unpack_from(sections[16])
    if len(sections[16]) != 4+count*VERTEX.size:
        raise ValueError("vertex stride mismatch")
    vertices = tuple(VERTEX.iter_unpack(sections[16][4:]))
    if not all(isfinite(v) for vertex in vertices for v in vertex):
        raise ValueError("nonfinite vertex")
    cells = read_cells(sections[18], size)
    faces = read_faces(sections[23], count)
    if any(i >= len(faces) for cell in cells for i in cell):
        raise ValueError("cell references an unknown face")
    return Mesh(size, step, vertices, faces, cells)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("maps", type=Path)
    args = parser.parse_args()
    first = None
    for name in LAYOUT:
        mesh = read_mesh(args.maps/name)
        links = mesh.verify()
        heights = [v[1] for i, ids in enumerate(links) if ids for v in mesh.points(i)]
        ranges = []
        for cell in mesh.cells:
            if cell:
                ys = [p[1] for i in cell for p in mesh.points(i)]
                ranges.append(max(ys)-min(ys))
        print(name, mesh.size, "step", mesh.step, "vertices", len(mesh.vertices),
              "triangles", len(links), "exact XZ matches", len(links))
        print("links", sum(map(len, links)), "linked faces", sum(map(bool, links)),
              "shared", sum(len(ids)>1 for ids in links), "nonempty cells", len(ranges))
        print("linked vertex Y range", min(heights), max(heights),
              "cell lists spanning over one step", sum(v>mesh.step for v in ranges))
        if name == "cretaceous13.zon":
            first = mesh
        if name == "cretaceous24.zon":
            print("Both hunt meshes and grid lists identical", first == mesh)


if __name__ == "__main__":
    main()
