"""Offline triangle clipping against synthetic poses on a pinned hunt mesh."""
import argparse
from math import radians
from pathlib import Path

from hunt_mesh import read_mesh
from hunt_pitch import footprint, read_scene, trig
from hunt_sampling import list_slots, sample_grid
from hunt_view import View, retain_and_extend, tiles
from projection import REF, candidate, legacy


def surface(points, x, z):
    """Interpolate Y in XZ. A vertical wall cannot set an unambiguous height."""
    (a, b, c), (d, e, f), (g, h, i) = points
    det = (d-a)*(i-c)-(g-a)*(f-c)
    if abs(det) < 1e-12:
        return None
    u = ((x-a)*(i-c)-(z-c)*(g-a))/det
    v = ((z-c)*(d-a)-(x-a)*(f-c))/det
    if min(u, v, 1-u-v) < -1e-9:
        return None
    return b + u*(e-b) + v*(h-b)


def origins(mesh):
    """Stratified 4 by 4 sample, one eighth of a cell above the highest crossing."""
    w, h = mesh.size
    for z in range(h//8, h, h//4):
        for x in range(w//8, w, w//4):
            px, pz = x+.25, z+.75
            heights = [surface(mesh.points(i), px*mesh.step, pz*mesh.step)
                       for i in mesh.cells[z*w+x]]
            height = max((y for y in heights if y is not None), default=None)
            if height is None:
                raise ValueError(f"no surface at {px}, {pz}")
            yield px, height/mesh.step+.125, pz


def clip(poly, planes):
    """Clip a convex polygon against inward half-spaces, retaining boundary contact."""
    for a, b, c, d in planes:
        if not poly:
            break
        result = []
        previous = poly[-1]
        distance = a*previous[0]+b*previous[1]+c*previous[2]+d
        for point in poly:
            other = a*point[0]+b*point[1]+c*point[2]+d
            if (other >= 0) != (distance >= 0):
                t = distance/(distance-other)
                result.append(tuple(u+(v-u)*t for u, v in zip(previous, point)))
            if other >= 0:
                result.append(point)
            distance, previous = other, point
        poly = result
    return poly


def planes(view, scene):
    mx, my = candidate(legacy(view.fov, REF), view.aspect)
    return ((0, 0, 1, -scene.near/scene.spacing), (0, 0, -1, scene.far/scene.spacing),
            (mx, 0, 1, 0), (-mx, 0, 1, 0), (0, my, 1, 0), (0, -my, 1, 0))


def camera_space(points, eye, pitch, yaw, roll=0, direction=trig):
    sx, cx = direction(radians(-pitch))
    sy, cy = direction(radians(yaw))
    sz, cz = direction(radians(-roll))
    result = []
    for a, b, c in points:
        x, y, z = a-eye[0], b-eye[1], c-eye[2]
        x, z = x*cy-z*sy, x*sy+z*cy
        y, z = y*cx+z*sx, z*cx-y*sx
        result.append((x*cz+y*sz, y*cz-x*sz, z))
    return result


def unselected(mesh, links, selected, columns):
    """A shared triangle survives if any cell referencing it is selected."""
    return {face for cell in columns-selected for face in mesh.cells[cell]
            if selected.isdisjoint(links[face])}


def in_map(points, size):
    w, h = size
    return clip(points, ((1, 0, 0, 0), (-1, 0, 0, w), (0, 0, 1, 0), (0, 0, -1, h)))


def witness(scene, direction, mesh, links, poses):
    """Check all linked triangles in one pose, without the column prefilter."""
    eye, = (p for p in poses if p[0] == 40.25 and p[2] == 8.75)
    origin = eye[0], eye[2]
    pitch, yaw = 75, 180
    ref, wide = View(scene.fov, REF), View(scene.fov, 16/9)
    args = scene.span, scene.size, origin, yaw
    old = sample_grid(direction, scene.fov, *args)
    other = sample_grid(direction, wide.half_angle*2, *args)
    union = retain_and_extend(old, other, list_slots(scene.span))
    selected = set(union)
    columns = tiles(footprint(wide, scene, direction, pitch, yaw, 0, None),
                    *scene.size, origin, 0)
    extended = retain_and_extend(union, columns, list_slots(scene.span))
    covered = set(extended)
    base, target = planes(ref, scene), planes(wide, scene)
    mx, my = candidate(legacy(scene.fov, REF), wide.aspect)
    omissions = []
    count = 0
    for i, ids in enumerate(links):
        if not ids:
            continue
        count += 1
        points = [tuple(x/mesh.step for x in pt) for pt in mesh.points(i)]
        view = camera_space(in_map(points, mesh.size), eye, pitch, yaw, direction=direction)
        poly = clip(view, target)
        if not poly:
            continue
        if ids.isdisjoint(covered):
            raise ValueError("triangle outside conservative column coverage")
        if ids.isdisjoint(selected):
            if clip(view, base):
                raise ValueError("unexpected baseline overlap")
            xy = [(mx*x/z, my*y/z) for x, y, z in poly]
            area = abs(sum(x*v-y*u for (x, y), (u, v) in zip(xy, xy[1:]+xy[:1])))/2
            if not area > 0:
                raise ValueError("boundary contact only")
            omissions.append((i, area))
    print("Full scan", count, "linked faces at eye", eye, "pitch", pitch, "yaw", yaw)
    print("Missing face IDs with normalized area", omissions)
    print("Modeled cell counts before and after column extension", len(union), len(extended))
    if [i for i, _ in omissions] != [43764]:
        raise ValueError("unexpected full scan result")


def measure(scene, direction, mesh, links, poses, aspect, pitches):
    ref, wide = View(scene.fov, REF), View(scene.fov, aspect)
    ref_planes, wide_planes = planes(ref, scene), planes(wide, scene)
    w, h = mesh.size
    totals = {pitch: [0]*8 for pitch in pitches}
    for yaw in range(0, 360, 45):
        shapes = {p: footprint(wide, scene, direction, p, yaw, 0, None) for p in pitches}
        for eye in poses:
            origin = eye[0], eye[2]
            args = scene.span, scene.size, origin, yaw
            old = sample_grid(direction, scene.fov, *args)
            sweep = sample_grid(direction, wide.half_angle*2, *args)
            ordered = retain_and_extend(old, sweep, list_slots(scene.span))
            merged = set(ordered)
            old = set(old)
            for pitch in pitches:
                columns = tiles(shapes[pitch], w, h, origin, 0)
                extended = retain_and_extend(ordered, columns, list_slots(scene.span))
                if extended[:len(ordered)] != ordered:
                    raise ValueError("column extension changed earlier selection")
                missing = unselected(mesh, links, old, columns)
                any_old = any_merged = only_wide = 0
                for face in missing:
                    points = [tuple(x/mesh.step for x in pt) for pt in mesh.points(face)]
                    points = in_map(points, mesh.size)
                    view = camera_space(points, eye, pitch, yaw, direction=direction)
                    if not clip(view, wide_planes):
                        continue
                    any_old += 1
                    if links[face].isdisjoint(merged):
                        any_merged += 1
                        only_wide += not clip(view, ref_planes)
                row = totals[pitch]
                row[0] += bool(columns-merged)
                row[1] += bool(any_old)
                row[2] += bool(any_merged)
                row[3] += bool(only_wide)
                row[4] += only_wide
                row[5] = max(row[5], only_wide)
                row[6] = max(row[6], len(extended)-len(ordered))
                row[7] = max(row[7], len(extended))
    return totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--witness", action="store_true", help="verify a 16:9 example by full scan")
    args = parser.parse_args()
    scene, direction = read_scene(args.image, args.dump)
    mesh = read_mesh(args.image.parent/"Home"/"maps"/"cretaceous13.zon")
    if scene.size != mesh.size or mesh.size != (64, 64) or mesh.step*16 != scene.spacing:
        raise ValueError("unrecognized map-camera scaling")
    links = mesh.verify()
    poses = tuple(origins(mesh))
    if args.witness:
        witness(scene, direction, mesh, links, poses)
        return
    print("Synthetic views per row", len(poses)*8, "zero roll, no occlusion test")
    print("aspect pitch  column gaps | face gaps before / after | outside 4:3 views / faces / peak | peak added / total cells")
    for aspect in (16/9, 3440/1440, 32/9):
        rows = measure(scene, direction, mesh, links, poses, aspect,
                       (-75, -60, -45, -30, 0, 30, 45, 60, 75))
        for pitch, result in rows.items():
            print(f"{aspect:.3f} {pitch:4}", *(f"{k:7}" for k in result))
        print(f"Summary {aspect:.3f}", *(sum(column) if i < 5 else max(column)
                                         for i, column in enumerate(zip(*rows.values()))))


if __name__ == "__main__":
    main()
