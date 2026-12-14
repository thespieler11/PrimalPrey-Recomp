"""Analyze mode 2 layer counts and per-cell group filtering without fabricating group IDs."""
import argparse
from pathlib import Path
from struct import unpack_from

from hunt_capacity import PITCHES, preflight, slots
from hunt_faces import origins
from hunt_mesh import LAYOUT, read_mesh
from hunt_pitch import footprint, read_scene
from hunt_sampling import sample_grid
from hunt_subsets import check_filters
from hunt_view import View, tiles, verify_image
from projection import BASE, REF


def check_conversion(data):
    check_filters(data)
    site = 0x538921
    op, rel = unpack_from("<Bi", data, site-BASE)
    if op != 0xe8 or site+5+rel != 0x537390:
        raise ValueError("conversion dispatch mismatch")
    for va, value in ((0x5383c8, 12), (0x5383f0, 8), (0x538481, 40), (0x5384a0, 40),
                      (0x538508, 8), (0x5385c9, 8), (0x53851c, 24), (0x5385dd, 24),
                      (0x5385a0, 16), (0x53866a, 24), (0x538675, 32), (0x53983f, 32)):
        if data[va-BASE] != value:
            raise ValueError(f"unexpected conversion operand {va:X}")


def counts(mesh):
    """One first-layer reference per linked face, other layers in a second list."""
    if len(mesh.faces) != len(mesh.layers) or not all(1 <= len(v) <= 127 for v in mesh.layers):
        raise ValueError("unknown or unsupported layer counts")
    result = []
    for faces in mesh.cells:
        row = (len(faces), sum(len(mesh.layers[i])-1 for i in faces))
        if max(row) > 32767:
            raise ValueError("cell count outside signed word range")
        result.append(row)
    return result


def reduce_groups(layer_groups):
    """Model 00538450–00538680 given resolved, signed group IDs per face layer."""
    first, rest = [], []
    for ids in layer_groups:
        if not ids or any(type(i) is not int or not -(1 << 31) <= i < (1 << 31) for i in ids):
            raise ValueError("missing group mapping")
        first.append(ids[0])
        rest.extend(ids[1:])
    seen = set()

    def distinct(ids):
        for i in ids:
            if i >= 0 and i not in seen:
                seen.add(i)
                yield i

    return tuple(distinct(first)), tuple(distinct(rest))


def peaks(scene, direction, poses, aspect, rows):
    """Upper bounds on group references, before any negative-ID or duplicate skips."""
    view = View(scene.fov, aspect)
    result = [0]*5
    for yaw in range(0, 360, 45):
        shapes = [footprint(view, scene, direction, p, yaw, 0, None) for p in PITCHES]
        for x, _, z in poses:
            args = scene.span, scene.size, (x, z), yaw
            old = sample_grid(direction, scene.fov, *args)
            sweep = sample_grid(direction, 2*view.half_angle, *args)
            original = sum(sum(rows[i]) for i in old)
            for shape in shapes:
                columns = tiles(shape, *scene.size, (x, z), 0) if aspect != REF else ()
                full = preflight(old, sweep, columns, scene.size, slots(scene.span, "setup"))
                first, rest = map(sum, zip(*(rows[i] for i in full)))
                total = first+rest
                result = list(map(max, result, (original, first, rest, total, total-original)))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    check_conversion(verify_image(args.image))
    scene, direction = read_scene(args.image, args.dump)
    for name in LAYOUT:
        mesh = read_mesh(args.image.parent/"Home"/"maps"/name)
        rows = counts(mesh)
        print(name, "input totals", tuple(map(sum, zip(*rows))),
              "per-cell peaks", tuple(map(max, zip(*rows))), "combined peak", max(map(sum, rows)))
        if name == "cretaceous13.zon":
            poses = tuple(origins(mesh))
            print("Setup model only, before filtering. No submitted draw count inferred.")
            print("aspect  original peak / first / later / extended total / peak increase")
            for aspect in (REF, 16/9, 3440/1440, 32/9):
                print(f"{aspect:.3f}", *(f"{v:8}" for v in peaks(scene, direction, poses, aspect, rows)))


if __name__ == "__main__":
    main()
