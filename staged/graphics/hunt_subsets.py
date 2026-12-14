"""Test the mode 1 flag calculation separately from converted mode 2 and live object links."""
import argparse
from collections import Counter
from pathlib import Path
from struct import unpack_from

from hunt_capacity import PITCHES, preflight, slots
from hunt_faces import origins
from hunt_mesh import LAYOUT, read_mesh
from hunt_pitch import footprint, read_scene
from hunt_sampling import sample_grid
from hunt_view import View, tiles, verify_image
from projection import BASE


def check_filters(data):
    """Validate selected operands on the already hash-checked disk image."""
    for va, fmt, expected in (
        (0x5348de, "II", (0x400c8, 2)), (0x4f4997, "I", 0x47268),
        (0x50a2c3, "I", 0x47268), (0x4f4909, "B", 0x1a),
        (0x4f4ae1, "B", 0x1a), (0x4f67e9, "B", 0x1a),
        (0x4f54f0, "B", 0x30), (0x4f5560, "B", 0x38),
        (0x4fafb2, "B", 0x30), (0x4fbf40, "B", 0x38),
        (0x4f4baf, "H", 0x014f), (0x4f4bb2, "H", 0x014e),
        (0x4f6808, "I", 1), (0x4f6828, "B", 1),
        (0x4f6834, "B", 0x07), (0x4f68a8, "B", 0x43),
        (0x4f692d, "B", 0x10), (0x4f693c, "B", 0x30),
        (0x4f694a, "BB", (0x18, 2)), (0x4f6954, "BB", (0x18, 1)),
        (0x4f695e, "BB", (0x18, 0)), (0x509cf5, "BB", (0x0c, 1)),
    ):
        observed = unpack_from("<"+fmt, data, va-BASE)
        if observed != (expected if isinstance(expected, tuple) else (expected,)):
            raise ValueError(f"unexpected cell filter at {va:X}")
    for site, target in ((0x53488c, 0x538690), (0x5348cb, 0x539490),
                         (0x50a2ce, 0x4fbf70), (0x50a2dc, 0x4faf00),
                         (0x50a2e3, 0x509aa0), (0x509d06, 0x501660)):
        op, rel = unpack_from("<Bi", data, site-BASE)
        if op != 0xe8 or site+5+rel != target:
            raise ValueError(f"unexpected draw or conversion path at {site:X}")
    for va in (0x4fa0c6, 0x4fa3ab, 0x4fa690):
        if (unpack_from("<BB", data, va+3-BASE) != (0x18, 0) or
                unpack_from("<I", data, va+0x27-BASE) != (0x71f0,)):
            raise ValueError(f"unexpected subset append at {va:X}")


def classify(base, layer):
    """Compare sampled (min Y, max Y) pairs. None means no samples for the code."""
    if layer is None:
        return 0
    if base is None:
        return None
    if layer[1] <= base[0]:
        return 0
    return 1 if layer[0] < base[1] else 2


def water_index(mesh):
    """Cross-check both directions of the observed mapping in these three files."""
    water = mesh.textures.index("GroundTexture-water--24-0")
    for code, ids in zip(mesh.face_codes, mesh.layers, strict=True):
        if (code == 0x43 and ids != (water,)) or (code != 0x43 and water in ids):
            raise ValueError("unexpected association between face code and texture")
    return water


def flags(mesh, *, carry=False, first_corner=1):
    """Default to local evidence. The carry model is only a sensitivity check."""
    if len(mesh.face_codes) != len(mesh.faces):
        raise ValueError("face codes unavailable")
    if first_corner not in (0, 1):
        raise ValueError("unsupported corner index")
    ranges = []
    for i, code in enumerate(mesh.face_codes):
        heights = [v[1] for v in mesh.points(i)[first_corner:]]
        ranges.append((code, min(heights), max(heights)))

    previous = None
    for ids in mesh.cells:
        bounds = {}
        for face in ids:
            code, low, high = ranges[face]
            if code in (0x07, 0x43):
                a, b = bounds.get(code, (low, high))
                bounds[code] = min(a, low), max(b, high)
        base = bounds.get(0x07)
        if base is not None:
            previous = base
        yield classify(previous if carry else base, bounds.get(0x43))


def bounds(ids, states):
    """Lower and upper counts for the first subset only."""
    low = sum(states[i] in (1, 2) for i in ids)
    return low, low + sum(states[i] is None for i in ids)


def additions(scene, direction, mesh, states, aspect):
    view = View(scene.fov, aspect)
    poses = tuple(origins(mesh))
    counts = Counter()
    for yaw in range(0, 360, 45):
        shapes = [footprint(view, scene, direction, p, yaw, 0, None) for p in PITCHES]
        for x, _, z in poses:
            args = scene.span, scene.size, (x, z), yaw
            old = sample_grid(direction, scene.fov, *args)
            sweep = sample_grid(direction, view.half_angle*2, *args)
            for shape in shapes:
                columns = tiles(shape, *scene.size, (x, z), 0)
                full = preflight(old, sweep, columns, scene.size, slots(scene.span, "setup"))
                new = full[len(old):]
                low, high = bounds(new, states)
                counts["views"] += 1
                counts["flagged"] += low > 0
                counts["unknown"] += high > low
                counts["max_extra"] = max(counts["max_extra"], high)
                counts["max_total"] = max(counts["max_total"], bounds(full, states)[1])
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    check_filters(verify_image(args.image))
    scene, direction = read_scene(args.image, args.dump)
    for name in LAYOUT:
        mesh = read_mesh(args.image.parent/"Home"/"maps"/name)
        print(name, "texture names", len(mesh.textures), "layer IDs", sum(map(len, mesh.layers)),
              "water index", water_index(mesh), "water faces", mesh.face_codes.count(0x43))
        states = tuple(flags(mesh))
        carried = tuple(flags(mesh, carry=True))
        changed = sum(a != b for a, b in zip(states, flags(mesh, first_corner=0)))
        print(name, "hypothetical mode 1 only", dict(Counter(states)), "include corner zero changes", changed)
        print("Carry hypothesis on unresolved cells", dict(Counter(
            b for a, b in zip(states, carried) if a is None)))
        if name == "cretaceous13.zon":
            print("Setup budget only. No object links inferred.")
            for aspect in (16/9, 3440/1440, 32/9):
                print(f"{aspect:.3f}", dict(additions(scene, direction, mesh, states, aspect)))


if __name__ == "__main__":
    main()
