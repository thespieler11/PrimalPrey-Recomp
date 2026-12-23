"""Read-only tag 0x47 shadow budget and mode 2 receiver footprint study."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
from struct import unpack_from

from hunt_mesh import LAYOUT, read_mesh
from hunt_shared import MAX_BASE, RECORDS, check_writers, natural
from hunt_view import verify_image
from projection import BASE
from stx_inventory import inspect

SLOTS = 56
LIMIT = 483
SHADOW = "Home/2d art/Overlays/Generic_Shadow.stx"
SHADOW_HASH = "8bb4d5bd84a91831fa1753f6b1caf15f76f2f443ee940d411bf9e230e358b854"


def check_shadow_path(data):
    """Check selected operands in the hash-pinned image. Never call game code."""
    check_writers(data)

    def expect(site, fmt, expected):
        if unpack_from("<"+fmt, data, site-BASE)[0] != expected:
            raise ValueError(f"unexpected shadow operand at {site:X}")

    for offset, target in ((0x25c, 0x512e30), (0x264, 0x511a80), (0x26c, 0x5121b0),
                           (0x274, 0x5128d0), (0x278, 0x4f7650), (0x290, 0x510820),
                           (0x288, 0x5124e0), (0x28c, 0x512570), (0x5c, 0x4dd900)):
        expect(0x5c4ae4+offset, "I", target)
    for site, value in ((0x4f765d, SLOTS*60), (0x4f7667, 3*60), (0x4f76ad, 0x5fce24),
                        (0x4f7756, 0x5fce30), (0x50ab4f, 0x5fce24), (0x50ab5c, 0x5fce24),
                        (0x50aba5, 0x25c), (0x513170, 0x264), (0x513180, 0x26c),
                        (0x51319c, 0x274), (0x51307d, 0x214), (0x512106, 0x290),
                        (0x5121c8, 0x214), (0x50ac2b, 0x94), (0x50acb3, 0x47350),
                        (0x50b135, 0x230), (0x50b13b, 0x230*SLOTS),
                        (0x5128e5, 0x228), (0x5129dd, 0x22c), (0x5129e7, 0x228),
                        (0x512a48, 0x288), (0x512a9d, 0x28c), (0x512b11, 0x5fd55c),
                        (0x512b66, 0x22c), (0x512b6e, 0x228)):
        expect(site, "I", value)
    for site, raw in ((0x502e17, "83 f9 50"), (0x511fd6, "f6 c1 01"),
                      (0x510828, "81 bb 14 02 00 00"), (0x510832, "0f 8f"),
                      (0x510866, "45"), (0x5121dd, "89 7d 30"), (0x50ac62, "8b 46 30"),
                      (0x50ac96, "6a 03"), (0x500b64, "0f bf 40 08"),
                      (0x500bb5, "83 c3 03"), (0x500bb8, "83 c0 03"),
                      (0x51293b, "66 89 07"), (0x5129e4, "0f af 8d"),
                      (0x5129eb, "d1 e1"), (0x5129f4, "f3 ab"), (0x5129fc, "f3 aa"),
                      (0x512b15, "75 2d"), (0x512b34, "ff 52 5c"), (0x512b93, "ff 51 1c")):
        code = bytes.fromhex(raw)
        expect(site, f"{len(code)}s", code)
    expect(0x51082e, "I", LIMIT-1)
    expect(0x510834, "i", 0x5109f5-0x510838)
    # Mode 2 marks before plane tests. The cleanup at the end of this traversal
    # and the conditional call later in the frame address different marker sets.
    for site, target in ((0x511fe2, 0x4eae60), (0x512159, 0x4eac50),
                         (0x50a2f1, 0x50a660), (0x50a34b, 0x50b1a0),
                         (0x4ead1a, 0x4eaeb0)):
        expect(site, "B", 0xe8)
        expect(site+1, "i", target-site-5)
    for site, value in ((0x4eae62, 0x47230), (0x4eac6e, 0x471fc),
                        (0x4eaec8, 0x47230), (0x5c4ae4+0x1bc, 0x4eacd0)):
        expect(site, "I", value)
    for site, raw in ((0x511fe7, "83 f8 01 0f 84 20 01 00 00"),
                      (0x4eae7e, "c6 00 01"), (0x4eaed0, "88 14 3e"),
                      (0x50b4fb, "75 0a 8b 16 8b ce ff 92 bc 01 00 00"),
                      (0x4eacd3, "83 7e 10 02 75 46"), (0x4ead0c, "83 f8 02 75 0e")):
        code = bytes.fromhex(raw)
        expect(site, f"{len(code)}s", code)
    sizes = unpack_from("<3I", data, 0x5fce24-BASE)
    counts = unpack_from("<3I", data, 0x5fce30-BASE)
    ends = unpack_from("<3I", data, 0x5fce40-BASE)
    if sizes != (64, 32, 16) or counts != (8, 16, 32) or ends != (8, 24, SLOTS):
        raise ValueError("unknown shadow texture tiers")
    return tuple(zip(counts, sizes))


def capacity(vertices_used, indexed_used):
    """Additional tag 0x47 triangles by signed source base and setup queue length."""
    natural(vertices_used)
    if natural(indexed_used) > RECORDS:
        raise ValueError("queue already over budget")
    return min(RECORDS-indexed_used, max(0, (MAX_BASE-vertices_used)//3+1))


@dataclass(frozen=True)
class Demand:
    triangles: int
    source_vertices: int
    indexed_records: int
    last_base: int | None
    fits: bool


def demand(references, slots, *, vertices_used=0, indexed_used=0):
    """Count emission visits, including repeated references to an active cache slot.

    references contains the first 56 +94 values. slots contains the resolved +30
    count for state 1, None for a known inactive slot. Reject partial snapshots.
    """
    if len(references) != SLOTS or len(slots) != SLOTS:
        raise ValueError("need all shadow records and slot states")
    if any(n is not None and natural(n) > LIMIT for n in slots):
        raise ValueError("unexpected shadow triangle count")
    total = 0
    for ref in references:
        if type(ref) is not int or ref >= SLOTS:
            raise ValueError("invalid shadow slot reference")
        if ref >= 0 and slots[ref] is not None:
            total += slots[ref]
    room = capacity(vertices_used, indexed_used)
    last = vertices_used+3*(total-1) if total else None
    return Demand(total, total*3, total, last, total <= room)


def receiver_masks(mesh):
    """One bit per face's first layer. Filter bit zero before union across cells."""
    if len(mesh.cells) != mesh.size[0]*mesh.size[1]:
        raise ValueError("incomplete grid")
    masks = []
    for cell in mesh.cells:
        mask = 0
        for face in cell:
            if mesh.face_codes[face] & 1:
                mask |= 1 << face
        masks.append(mask)
    return masks


def windows(masks, size, side):
    """Count distinct eligible first layers in each in-bounds square before planes."""
    w, h = size
    if len(masks) != w*h or type(side) is not int or not 1 <= side <= min(w, h):
        raise ValueError("invalid receiver window")
    rows = []
    for z in range(h):
        for x in range(w-side+1):
            mask = 0
            for dx in range(side):
                mask |= masks[z*w+x+dx]
            rows.append(mask)
    stride = w-side+1
    for z in range(h-side+1):
        for x in range(stride):
            mask = 0
            for dz in range(side):
                mask |= rows[(z+dz)*stride+x]
            yield mask.bit_count()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    image = parser.parse_args().image
    tiers = check_shadow_path(verify_image(image))
    path = image.parent/SHADOW
    if sha256(path.read_bytes()).hexdigest() != SHADOW_HASH:
        raise ValueError("unexpected generic shadow texture")
    print("Generic shadow format, width, height, mips, regions", inspect(path))
    print("Requested slot counts and square sides", tiers)
    clears = tuple(2*side*side for _, side in tiers)
    print("Bytes cleared per successful refresh by tier", clears,
          "one clear per slot", sum(n*size for (n, _), size in zip(tiers, clears)))
    print("All slots saturated, zero prior use, arithmetic only",
          demand(tuple(range(SLOTS)), (LIMIT,)*SLOTS))
    print("Square side / cases / peak distinct first layers / cases above per-slot limit")
    for name in LAYOUT:
        mesh = read_mesh(image.parent/"Home/maps"/name)
        masks = receiver_masks(mesh)
        print(name)
        for k in (1, 2, 3, 4, 5, 6, 8):
            result = list(windows(masks, mesh.size, k))
            print(k, len(result), max(result), sum(v > LIMIT for v in result))


if __name__ == "__main__":
    main()
