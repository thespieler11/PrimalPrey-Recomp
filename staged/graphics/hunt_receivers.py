"""Offline mode 2 receiver selection, with explicit marker lifetime hypotheses."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from math import isfinite
from pathlib import Path
from struct import unpack_from

from hunt_mesh import LAYOUT, read_mesh
from hunt_shadows import LIMIT, check_shadow_path
from hunt_view import verify_image
from projection import BASE, DUMP


@dataclass(frozen=True)
class Controls:
    bypass: int
    padding: int
    zero_age: int
    other_age: int


def incident_controls(path):
    """Read only the receiver controls and two cache timers from the pinned dump."""
    data = path.read_bytes()
    if sha256(data).hexdigest() != DUMP:
        raise ValueError("unexpected incident dump")
    count, directory = unpack_from("<II", data, 8)
    memory, = (rva for kind, _, rva in (unpack_from("<III", data, directory+12*i)
                                        for i in range(count)) if kind == 5)
    def field(addr, fmt="i"):
        for i in range(unpack_from("<I", data, memory)[0]):
            va, size, pos = unpack_from("<QII", data, memory+4+16*i)
            if va <= addr and addr+4 <= va+size:
                return unpack_from("<"+fmt, data, pos+addr-va)[0]
        raise ValueError("missing receiver globals")

    return Controls(field(0x792464, "B"), field(0x792468), field(0x792460), field(0x5fce50))


def expired(kind, stamp, now, controls):
    """Timer decision for an existing owner slot, before linkage or allocation."""
    if type(kind) is not int or kind not in (0, 1, 2):
        raise ValueError("unknown descriptor kind")
    if any(type(t) is not int or not 0 <= t < 2**32 for t in (stamp, now)):
        raise ValueError("expected unsigned ticks")
    delta = (now-stamp) & 0xffffffff
    if delta >= 2**31:
        delta -= 2**32
    return delta > (controls.zero_age if kind == 0 else controls.other_age)


def audit(data):
    """Check local ordering only. Calls return normally and are not inlined."""
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32

    check_shadow_path(data)
    decoder = Cs(CS_ARCH_X86, CS_MODE_32)

    def read(site, fmt="I"):
        return unpack_from("<"+fmt, data, site-BASE)[0]

    def direct(site, target):
        if read(site, "B") != 0xe8 or site+5+read(site+1, "i") != target:
            raise ValueError(f"unexpected marker helper at {site:X}")

    direct(0x4f3bdc, 0x4eaef0)  # Setup bulk clear
    direct(0x4f0b16, 0x4eac50)  # The other marker array, immediately before +47230
    for va, value in ((0x50b527, 0x1c0), (0x512024, 0x120), (0x5120d2, 0x792464),
                      (0x512056, 0x5c0bf8), (0x51207e, 0x5c0bf8), (0x5120a6, 0x5c0bf8)):
        if read(va) != value:
            raise ValueError(f"unexpected receiver operand at {va:X}")
    if read(0x5c0bf8, "d") != 0:
        raise ValueError("changed plane threshold")
    for site, raw in ((0x4dc3f8, "8b 57 70 89 96 84 42 00 00 8b 47 74 89 86 88 42 00 00"),
                      (0x502e35, "66 89 54 08 10"), (0x50a6cb, "ff 15 30 0a 5c 00"),
                      (0x50a6d1, "8b 93 90 00 00 00 8b 0d 50 ce 5f 00"),
                      (0x50a6dd, "2b c2 3b c1 7e 06 66 39 7b 10 75 0e"),
                      (0x50a6e9, "3b 05 60 24 79 00 7e 49 66 39 7b 10 75 43"),
                      (0x50aba9, "ff 15 30 0a 5c 00 8b 54 24 28 89 83 90 00 00 00")):
        code = bytes.fromhex(raw)
        if data[site-BASE:site-BASE+len(code)] != code:
            raise ValueError(f"unexpected cache operand at {site:X}")

    # Cut the clear call out of each control-flow graph. Before-scan routes
    # must lose every path to the mark. After-scan routes must lose every
    # normal return reachable from the mark.
    for slot, start, end, clear, mark in (
            (0x190, 0x4e2ea0, 0x4e3eb0, 0x4e3b75, 0x4e3bd1),
            (0x194, 0x4e4880, 0x4e6190, 0x4e5182, 0x4e51d8),
            (0x1c0, 0x4eeac0, 0x4f0c03, 0x4f0b1d, 0x4f07e7),
            (0x264, 0x511a80, 0x512168, 0x512159, 0x511fe2)):
        if read(0x5c4ae4+slot) != start:
            raise ValueError("changed parser slot")
        direct(mark, 0x4eae60)
        direct(clear, 0x4eac50 if slot == 0x264 else 0x4eaeb0)
        graph = {}
        exits = set()
        for pc, n, op, arg in decoder.disasm_lite(data[start-BASE:end-BASE], start):
            if slot == 0x264 and op == "call" and arg in ("0x4eaeb0", "0x4eaef0"):
                raise ValueError("direct mode 2 reset inside shadow scan")
            if op == "ret":
                exits.add(pc)
                graph[pc] = ()
            elif op.startswith("j"):
                dest = int(arg, 16)
                graph[pc] = (dest,) if op == "jmp" else (dest, pc+n)
            elif op.startswith("loop"):
                raise ValueError("unhandled loop")
            else:
                graph[pc] = (pc+n,)
        if mark not in reachable(graph, start) or clear not in graph:
            raise ValueError("missing receiver path")
        if clear < mark:
            if mark in reachable(graph, start, clear):
                raise ValueError("mark can bypass initial reset")
        elif not exits & reachable(graph, mark) or exits & reachable(graph, mark, clear):
            raise ValueError("unverified cleanup before return")


def reachable(graph, start, stop=None):
    pending = [start]
    visited = set()
    while pending:
        pc = pending.pop()
        if pc == stop or pc in visited:
            continue
        if pc not in graph:
            raise ValueError(f"unresolved local branch at {pc:X}")
        visited.add(pc)
        pending.extend(graph[pc])
    return visited


@dataclass(frozen=True)
class Build:
    # IDs are file face ordinals, one per first layer. No converted group IDs.
    newly_marked: frozenset
    outside: frozenset
    accepted: tuple
    over_limit: tuple


def build(mesh, bounds, planes, *, prior, bypass):
    """Replay one fresh descriptor using inclusive, already clamped cell bounds."""
    x0, z0, x1, z1 = bounds
    width, height = mesh.size
    if (any(type(i) is not int for i in bounds) or not 0 <= x0 <= x1 < width
            or not 0 <= z0 <= z1 < height or len(mesh.cells) != width*height):
        raise ValueError("invalid grid bounds")
    if (type(bypass) is not bool or len(planes) != 6 or
            any(len(p) != 4 or not all(map(isfinite, p)) or not any(p[:3]) for p in planes)):
        raise ValueError("need six finite planes and explicit bypass state")
    if not isinstance(prior, frozenset) or any(type(i) is not int or not 0 <= i < len(mesh.faces)
                                               for i in prior):
        raise ValueError("invalid initial first-layer markers")
    marked, outside, passed = set(), set(), []
    for x in range(x0, x1+1):
        for z in range(z0, z1+1):
            for face in mesh.cells[z*width+x]:
                if not mesh.face_codes[face] & 1 or face in prior or face in marked:
                    continue
                marked.add(face)
                points = mesh.points(face)
                rejected = any(all(c*pz+b*py+a*px+d < 0 for px, py, pz in points)
                               for a, b, c, d in planes)
                if rejected and not bypass:
                    outside.add(face)
                else:
                    passed.append(face)
    return Build(frozenset(marked), frozenset(outside), tuple(passed[:LIMIT]), tuple(passed[LIMIT:]))


def cell_probe(mesh, cell, pad):
    """Central half of a cell in X and Z. Include the entire map height."""
    z, x = divmod(cell, mesh.size[0])
    s = mesh.step
    planes = ((1, 0, 0, -(x+.25)*s), (-1, 0, 0, (x+.75)*s),
              (0, 0, 1, -(z+.25)*s), (0, 0, -1, (z+.75)*s),
              (0, 1, 0, pad), (0, -1, 0, pad))
    return (x, z, x, z), planes


def pairs(width, height):
    for i in range(width*height):
        if i % width != width-1:
            yield i, i+1
            yield i+1, i
        if i+width < width*height:
            yield i, i+width
            yield i+width, i


def study(mesh):
    pad = 1+max(abs(v[1]) for v in mesh.vertices)
    probes = [cell_probe(mesh, i, pad) for i in range(len(mesh.cells))]
    fresh = [build(mesh, *p, prior=frozenset(), bypass=False) for p in probes]
    if any(b.over_limit for b in fresh):
        raise ValueError("single-cell comparison requires no truncation")
    # Independent axis-aligned check. For this probe, each triangle must
    # overlap both X and Z intervals, with contacts at either end retained.
    for i, sample in enumerate(fresh):
        z, x = divmod(i, mesh.size[0])
        expected, touched = [], set()
        for face in mesh.cells[i]:
            if mesh.face_codes[face] & 1:
                touched.add(face)
                xs, _, zs = zip(*mesh.points(face))
                if (min(xs) <= (x+.75)*mesh.step and max(xs) >= (x+.25)*mesh.step and
                        min(zs) <= (z+.75)*mesh.step and max(zs) >= (z+.25)*mesh.step):
                    expected.append(face)
        if sample.newly_marked != touched or sample.accepted != tuple(expected):
            raise ValueError("ordered plane selection disagrees with coordinate ranges")
    total = changed = after_rejection = empty = 0
    peak = (0, 0, 0)
    witness = None
    for i, j in pairs(*mesh.size):
        first, second = fresh[i], fresh[j]
        # No truncation, so removing marked IDs must preserve survivor order.
        skipped = first.newly_marked.intersection(second.accepted)
        carry = build(mesh, *probes[j], prior=first.newly_marked, bypass=False)
        if carry.accepted != tuple(f for f in second.accepted if f not in skipped):
            raise ValueError("second selection disagrees with overlap count")
        total += 1
        changed += bool(skipped)
        rejected = len(skipped & first.outside)
        after_rejection += bool(rejected)
        empty += bool(skipped) and len(skipped) == len(second.accepted)
        candidate = (rejected, len(skipped), len(second.accepted))
        if candidate > peak:
            peak = candidate
            witness = i, j
    return total, changed, after_rejection, empty, peak, witness


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--dump", type=Path)
    args = parser.parse_args()
    image = args.image
    audit(verify_image(image))
    print("Verified local reset ordering at +190, +194, +1C0 and +264")
    if args.dump:
        controls = incident_controls(args.dump)
        print("Incident", controls)
        for kind in (0, 1, 2):
            print("Kind", kind, "expired at elapsed 0, 1, 100, 101 ticks",
                  tuple(expired(kind, 0, t, controls) for t in (0, 1, 100, 101)))
    print("Synthetic ordered neighbors / changed / after rejection / became empty /",
          "peak (rejected first, skipped, fresh count) / cell IDs")
    for name in LAYOUT:
        print(name, *study(read_mesh(image.parent/"Home/maps"/name)))


if __name__ == "__main__":
    main()
