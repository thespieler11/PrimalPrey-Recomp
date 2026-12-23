"""Read-only comparison of grid allocation routes and hypothetical extra cells."""
import argparse
from collections import Counter
from dataclasses import dataclass
from pathlib import Path
from struct import unpack_from

from hunt_faces import origins
from hunt_mesh import read_mesh
from hunt_pitch import footprint, read_scene
from hunt_sampling import allocation_slots, sample_grid
from hunt_view import View, retain_and_extend, tiles, verify_image
from projection import BASE, REF

PITCHES = (-75, -60, -45, -30, 0, 30, 45, 60, 75)


def check_routes(data):
    """Cross-check operands after the private build hash check in verify_image."""
    def expect(va, fmt, expected):
        if unpack_from("<"+fmt, data, va-BASE)[0] != expected:
            raise ValueError(f"unexpected allocation landmark {va:X}")

    expect(0x5c4ae4+0xbc, "I", 0x4fde20)
    expect(0x434ef7, "I", 0xbc)
    expect(0x434e1a, "I", 200)
    expect(0x5c1b70, "d", 3.141592)
    expect(0x5c5150, "d", .26315789803903855)
    for va in (0x4fde92, 0x4fe104):
        expect(va, "5s", bytes.fromhex("d1 f8 83 c0 04"))
    for va in (0x4f355f, 0x4fdf58, 0x4fe1cb):
        expect(va+2, "I", 0x5c089c)
        expect(va+13, "3s", bytes.fromhex("8d 1c 3f"))
        for offset in (17, 29, 41, 56, 68):
            site = va+offset
            expect(site, "B", 0xe8)
            expect(site+1, "i", 0x59aace-site-5)
    for start, last in ((0x4f3576, 55), (0x4fdf6f, 55), (0x4fe1e2, 50)):
        for delta, field in zip((0, 12, 27, 39, last), range(0x47380, 0x47391, 4)):
            expect(start+delta+2, "I", field)


def slots(span, route):
    if type(span) is not int or not 1 <= span <= 256:
        raise ValueError("span outside the reviewed diagnostic range")
    if route == "setup":
        return allocation_slots(span)
    if route in ("override", "restore"):
        return allocation_slots(span//2)
    raise ValueError("allocation route unavailable")


@dataclass(frozen=True)
class Selection:
    primary: tuple
    flagged: tuple
    linked: tuple


def preflight(reference, sweep, columns, size, capacity):
    """Construct an immutable proposal in two stages. Reject the entire proposal on failure."""
    w, h = size
    if (type(w) is not int or type(h) is not int or min(w, h) < 1 or w*h > 65536
            or type(capacity) is not int or capacity < 1):
        raise ValueError("unknown dimensions or list capacity")
    combined = retain_and_extend(reference, sweep, capacity)
    extended = retain_and_extend(combined, columns, capacity)
    if any(i >= w*h for i in extended):
        raise ValueError("cell outside active grid")
    return extended


def select(primary, flags, links):
    """Filter a preflighted list from explicit per-cell snapshots. No inferred object links."""
    if len(flags) != len(links):
        raise ValueError("inconsistent cell state")
    primary = tuple(primary)
    flagged, linked = [], []
    for i in primary:
        if type(i) is not int or not 0 <= i < len(flags):
            raise ValueError("missing cell")
        if type(flags[i]) is not int or not 0 <= flags[i] <= 255 or type(links[i]) is not bool:
            raise ValueError("unknown cell state")
        if flags[i]:
            flagged.append(i)
        if links[i]:
            linked.append(i)
    return Selection(primary, tuple(flagged), tuple(linked))


def audit(scene, direction, poses, aspect):
    view = View(scene.fov, aspect)
    initial = slots(scene.span, "setup")
    restored = slots(scene.span, "restore")
    stats = Counter()
    for yaw in range(0, 360, 45):
        shapes = [footprint(view, scene, direction, p, yaw, 0, None) for p in PITCHES]
        for x, _, z in poses:
            origin = x, z
            args = scene.span, scene.size, origin, yaw
            old = sample_grid(direction, scene.fov, *args)
            sweep = sample_grid(direction, view.half_angle*2, *args)
            combined = preflight(old, sweep, (), scene.size, initial)
            for shape in shapes:
                # Bypass the reference aspect. A wider route cannot alter 4:3.
                columns = tiles(shape, *scene.size, origin, 0) if aspect != REF else ()
                full = preflight(old, sweep, columns, scene.size, initial)
                if aspect == REF and full != old:
                    raise ValueError("reference changed")
                stats["views"] += 1
                for key, cells in (("old", old), ("union", combined), ("full", full)):
                    stats[key] = max(stats[key], len(cells))
                    stats[key+"_reject"] += len(cells) > restored
                try:
                    proposal = preflight(old, sweep, columns, scene.size, restored)
                except ValueError:
                    if len(full) <= restored:
                        raise
                else:
                    if proposal != full or len(full) > restored:
                        raise ValueError("inconsistent proposal")
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    check_routes(verify_image(args.image))
    scene, direction = read_scene(args.image, args.dump)
    mesh = read_mesh(args.image.parent/"Home"/"maps"/"cretaceous13.zon")
    poses = tuple(origins(mesh))
    print("Diagnostic span", scene.span, "setup slots", slots(scene.span, "setup"),
          "restored slots", slots(scene.span, "restore"))
    print("aspect  poses    peak old / union / extended    over restored old / union / extended")
    for aspect in (REF, 16/10, 16/9, 3440/1440, 32/9):
        row = audit(scene, direction, poses, aspect)
        print(f"{aspect:.3f}", *(f"{row[k]:7}" for k in
              ("views", "old", "union", "full", "old_reject", "union_reject", "full_reject")))


if __name__ == "__main__":
    main()
