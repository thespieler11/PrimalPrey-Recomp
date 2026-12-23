"""Replay modeled mode 2 coverage and queue loads without launching the game."""
import argparse
from pathlib import Path
from struct import unpack_from

from hunt_capacity import PITCHES, preflight, slots
from hunt_conversion import convert
from hunt_faces import camera_space, clip, in_map, origins, planes, unselected
from hunt_groups import check_conversion
from hunt_mesh import read_mesh
from hunt_pitch import footprint, read_scene
from hunt_placements import check_placement_path, summarize
from hunt_sampling import sample_grid
from hunt_shared import Entry, margins, measure, split_quads
from hunt_shadows import LIMIT, SLOTS, capacity, check_shadow_path, receiver_masks
from hunt_view import View, tiles, verify_image
from projection import BASE, REF


def check_queue(data):
    check_conversion(data)
    check_placement_path(data)
    check_shadow_path(data)
    for site, target in ((0x4faf07, 0x4eade0), (0x4fafcc, 0x4ead30), (0x4fb7ae, 0x4ead30),
                         (0x4fb10d, 0x4f30f0), (0x4fb8ef, 0x4f30f0),
                         (0x50a314, 0x500d40), (0x501303, 0x4f3370)):
        op, rel = unpack_from("<Bi", data, site-BASE)
        if op != 0xe8 or site+5+rel != target:
            raise ValueError("unexpected queue call")
    for site, value in ((0x4f35ed, 8192), (0x4f35dd, 8192*44), (0x4f3611, 32768*12),
                        (0x4f3627, 32768*12), (0x4fb3c4, 0x47350),
                        (0x4f36b6, 65536*2), (0x52ae34, 1450), (0x52ae76, 1450),
                        (0x4fec40, 1450), (0x4fed60, 0x71dc)):
        if unpack_from("<I", data, site-BASE)[0] != value:
            raise ValueError("unexpected queue capacity or offset")
    for site in (0x4fb008, 0x4fb7ea):
        if data[site-BASE:site-BASE+2] != b"\xa8\x01":
            raise ValueError("unexpected group bit test")
    if data[0x501314-BASE:0x501319-BASE] != bytes.fromhex("0f bf 44 16 08"):
        raise ValueError("unexpected signed base vertex read")


def selected(result, cells):
    """Distinct IDs across cells and both passes, assuming the later pass is enabled."""
    return {i for cell in cells for row in result.cells[cell] for i in row}


def load(result, seen, eligible):
    """Independent ceilings for the two exclusive texture branches at 004FAF00."""
    if len(result.sizes) > 65536:
        raise ValueError("word marker cleanup cannot represent all IDs")
    active = seen & eligible
    local = members = 0
    for i in active:
        vertices, triangles = result.sizes[i]
        local += vertices
        members += triangles
    return len(seen), len(active), local, members, 3*members


def vertex_capacity(count):
    """004F30F0 grows even for an exact fit. Assume an empty setup buffer."""
    if type(count) is not int or not 0 <= count < (1 << 25):
        raise ValueError("outside reviewed count range")
    capacity = 8192
    while count >= capacity:
        capacity *= 2
    return capacity


def index_bound(sizes):
    """Bound a batch of group entries in any order by its largest index/vertex ratio."""
    if not sizes or any(not (1 <= n <= 1450 and 1 <= t <= 13) for n, t in sizes):
        raise ValueError("unsupported group size")
    return max(1450*3*t//n for n, t in sizes)


def signed_bases_fit(triangles, start=0):
    """Each consecutive triangle stores its first vertex at record +8."""
    if min(triangles, start) < 0:
        raise ValueError("negative count or offset")
    return not triangles or start+3*(triangles-1) <= 32767


def compare(mesh, result, links, columns, eye, pitch, yaw, direction, target,
            old, merged, original_ids, merged_ids, full_ids):
    """Count poses with a clipped raw miss, then require an absent eligible group."""
    flags = [False]*4
    residual = []
    for i in unselected(mesh, links, old, columns):
        points = [tuple(x/mesh.step for x in pt) for pt in mesh.points(i)]
        view = camera_space(in_map(points, mesh.size), eye, pitch, yaw, direction=direction)
        if not clip(view, target):
            continue
        flags[0] = True
        flags[1] |= links[i].isdisjoint(merged)
        required = set(result.faces[i])
        if not required <= full_ids:
            raise ValueError("extension left a candidate layer uncovered")
        if mesh.face_codes[i] & 1:
            flags[2] |= not required <= original_ids
            if not required <= merged_ids:
                flags[3] = True
                residual.append((i, sorted(required-merged_ids)))
    return flags, sorted(residual)


def verify_peak(sizes, split_sources=0):
    """Exercise the two terrain paths separately with one synthetic texture key."""
    indexed = measure((Entry(0, 0x37, v, 3*t) for v, t in sizes), indexed=True)

    def expanded():
        start = 0
        for _, triangles in sizes:
            for _ in range(triangles):
                yield Entry(0, 1, 3, 3, start)
                start += 3
        # These use +4734C and do not advance the +47358 terrain base.
        for source in range(split_sources):
            yield from split_quads(0, source, .5, indexed=False)

    output = measure(expanded(), indexed=False)
    expected = 3*sum(t for _, t in sizes)+12*split_sources
    if indexed.indices > index_bound(sizes) or output.indices != expected:
        raise ValueError("unexpected terrain index peak")
    return indexed, output


def replay(scene, direction, mesh, result, links, aspect, placements):
    view = View(scene.fov, aspect)
    target = planes(view, scene)
    eligible = {i for code, ids in zip(mesh.face_codes, result.faces) if code & 1 for i in ids}
    poses = tuple(origins(mesh))
    peak = (0,)*5
    witnesses = {}
    misses = (0,)*4
    over = [0]*3
    grid_capacity = slots(scene.span, "setup")
    restore = slots(scene.span, "restore")
    # Charge each visit the densest single cell. These need not be distinct.
    # Terrain is entirely expanded, so its writes do not use indexed records.
    stress = SLOTS*min(LIMIT, max(mask.bit_count() for mask in receiver_masks(mesh)))
    short = restore_short = 0
    for yaw in range(0, 360, 45):
        shapes = {p: footprint(view, scene, direction, p, yaw, 0, None) for p in PITCHES}
        for eye in poses:
            origin = eye[0], eye[2]
            args = scene.span, scene.size, origin, yaw
            old = sample_grid(direction, scene.fov, *args)
            sweep = sample_grid(direction, 2*view.half_angle, *args) if aspect != REF else ()
            merged = preflight(old, sweep, (), scene.size, grid_capacity)
            old_set, merged_set = set(old), set(merged)
            original_ids, merged_ids = selected(result, old), selected(result, merged)
            for pitch, shape in shapes.items():
                columns = tiles(shape, *scene.size, origin, 0) if aspect != REF else set()
                full = preflight(old, sweep, columns, scene.size, grid_capacity)
                full_ids = merged_ids | selected(result, columns-merged_set)
                if not original_ids <= merged_ids <= full_ids:
                    raise ValueError("selection lost an earlier group")
                row = load(result, full_ids, eligible)
                for column in (1, 3):
                    if row[column] > peak[column]:
                        witnesses[column] = (origin, pitch, yaw, tuple(sorted(full_ids & eligible)))
                peak = tuple(map(max, peak, row))
                over[0] += row[4] >= 8192
                over[1] += not signed_bases_fit(row[3])
                over[2] += max(row[1], row[3]) > 32768
                if stress > capacity(row[4], 0):
                    short += 1
                    restore_short += len(full) <= restore
                flags, residual = compare(mesh, result, links, columns, eye, pitch, yaw, direction,
                                          target, old_set, merged_set, original_ids, merged_ids, full_ids)
                misses = tuple(a+b for a, b in zip(misses, flags))
                if residual:
                    print("Residual", origin, "pitch/yaw", pitch, yaw, "face/group", residual,
                          "cells", len(merged), len(full), "restore fits",
                          len(full) <= slots(scene.span, "restore"))
                if aspect == 16/9 and (eye[0], eye[2], pitch, yaw) == (40.25, 8.75, 75, 180):
                    ids = set(result.faces[43764])
                    print("Face 43764 code", mesh.face_codes[43764], "groups", sorted(ids),
                          "covered before/after", ids <= merged_ids, ids <= full_ids,
                          "cells", len(merged), len(full))
    print(f"{aspect:.3f}", "peaks", peak, "expanded capacity", vertex_capacity(peak[4]),
          "threshold counts", over, "misses", misses if aspect != REF else "bypass")
    print("Independent margins after terrain only", margins(peak[1], peak[3]))
    room = capacity(peak[4], 0)
    print("Tag 0x47 after expanded peak", room, "triangles, full slots and remainder",
          divmod(room, LIMIT), "single-cell stress", stress, "over budget", short,
          "of which fit restore grid", restore_short)
    for column, label in ((1, "indexed"), (3, "expanded")):
        origin, pitch, yaw, ids = witnesses[column]
        indexed, expanded = verify_peak(tuple(result.sizes[i] for i in ids))
        limit = indexed if column == 1 else expanded
        if limit.records != peak[column]:
            raise ValueError("terrain peak disagrees with queued records")
        print(label, "peak pose XZ/pitch/yaw", origin, pitch, yaw, "single texture", limit)
        if column == 3:
            _, mixed = verify_peak(tuple(result.sizes[i] for i in ids), placements.direct)
            print("Expanded terrain plus full-map split stress", mixed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    check_queue(verify_image(args.image))
    scene, direction = read_scene(args.image, args.dump)
    path = args.image.parent/"Home/maps/cretaceous13.zon"
    mesh = read_mesh(path, keep_face_data=True)
    placements = summarize(path)
    if scene.size != mesh.size or mesh.size != (64, 64) or mesh.step*16 != scene.spacing:
        raise ValueError("unrecognized map-camera scaling")
    result = convert(mesh)
    links = mesh.verify()
    print("Group-only batch upper bound", index_bound(result.sizes), "word indices")
    print("Setup model. Peaks: visited, bit-0 groups, local vertices, triangles, expanded vertices")
    print("Thresholds: growth, signed base, queue length. Misses: raw old/merged, eligible old/merged")
    for aspect in (REF, 16/9, 3440/1440, 32/9):
        replay(scene, direction, mesh, result, links, aspect, placements)


if __name__ == "__main__":
    main()
