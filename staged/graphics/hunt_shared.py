"""Offline queue arithmetic for the reviewed mode 2 and object submission paths."""
from dataclasses import dataclass
from struct import pack, unpack_from

from projection import BASE

RECORDS = 32768
WORDS = 65536
BATCH = 1450
MAX_BASE = 32767


def check_writers(data):
    """Use after verify_image and check_queue. Check both producers and consumers."""
    for site, target in ((0x50a2bc, 0x4fe420), (0x50a2dc, 0x4faf00),
                         (0x50a2e3, 0x509aa0), (0x509d06, 0x501660),
                         (0x504bad, 0x501660), (0x509a7a, 0x501660),
                         (0x5023c7, 0x4f30f0), (0x503168, 0x4f32d0),
                         (0x50a2ea, 0x4fd2c0), (0x4fddb2, 0x501660),
                         (0x50a2f1, 0x50a660), (0x50ac9f, 0x4f30f0),
                         (0x50a2f8, 0x4fe480), (0x50a2ff, 0x4fe9a0),
                         (0x50a306, 0x4feb90), (0x50a314, 0x500d40)):
        op, rel = unpack_from("<Bi", data, site-BASE)
        if op != 0xe8 or site+5+rel != target:
            raise ValueError(f"unexpected frame call at {site:X}")
    for site, value in ((0x4fe430, 0x47350), (0x4fe442, 0x47328), (0x4fe448, 0x4732c),
                        (0x502252, 0x47338), (0x50537d, 0x47350), (0x50948f, 0x47350),
                        (0x500d75, 0x71dc), (0x500dee, 0x47368), (0x500dfa, 0x71dc),
                        (0x501324, 0x47358), (0x4fe9ab, 0x513d40)):
        if unpack_from("<I", data, site-BASE)[0] != value:
            raise ValueError(f"unexpected queue operand at {site:X}")
    for site, tag in ((0x502242, 0), (0x5032b5, 7), (0x5039a4, 8), (0x505344, 2),
                      (0x505fc7, 4), (0x509449, 3), (0x4fd96d, 1), (0x4fd9cd, 6),
                      (0x50ac9c, 0x47)):
        if data[site-BASE] != tag:
            raise ValueError(f"unexpected object tag at {site:X}")


def natural(value):
    if type(value) is not int or value < 0:
        raise ValueError("missing or invalid count")
    return value


@dataclass(frozen=True)
class Margins:
    indexed_records: int
    expanded_records: int
    triangle_appends: int
    quad_appends: int
    expanded_indices: int


def margins(groups, triangles):
    """Independent terrain ceilings. Assume one texture run for expanded indices."""
    if natural(groups) > natural(triangles):
        raise ValueError("each group needs at least one triangle")
    start = 3*triangles
    if groups > RECORDS or triangles > RECORDS or start > WORDS or start-3 > MAX_BASE:
        raise ValueError("terrain alone exceeds reviewed limits")

    def room(vertices, indices):
        # One record per append. The *first* vertex must fit the signed base.
        bases = max(0, (MAX_BASE-start)//vertices+1)
        return min(RECORDS-triangles, bases, (WORDS-start)//indices)

    return Margins(RECORDS-groups, RECORDS-triangles, room(3, 3), room(4, 6), WORDS-start)


@dataclass(frozen=True)
class Entry:
    """Resolved consumer-order counts. Source and part are decoded, never pointers."""
    texture: int
    tag: int
    vertices: int
    indices: int
    source: int | None = None
    part: int | None = None
    declared: int | None = None  # indexed +2, required when the producer store is unresolved


def split_quads(texture, source, fraction, *, indexed, declarations=()):
    """Expand one eligible +4734C slot using the stored split fraction at 004FD94D.

    Return producer order. A later sort can separate records sharing the slot.
    """
    if type(indexed) is not bool or type(fraction) not in (int, float) or not 0 <= fraction <= 1:
        raise ValueError("expected a known route and finite split fraction in [0, 1]")
    fraction, = unpack_from("<f", pack("<f", fraction))
    tags = []
    if fraction < 1:
        tags.append(1 if indexed else 0)
    if fraction > 0:
        tags.append(6 if indexed else 4)
    if len(declarations) != (len(tags) if indexed else 0):
        raise ValueError("one observed count per indexed quad required")
    entries = tuple(Entry(texture, tag, 4, 6, source,
                          declared=declarations[i] if indexed else None)
                    for i, tag in enumerate(tags))
    for entry in entries:
        validate(entry, indexed)
    return entries


@dataclass(frozen=True)
class Peak:
    records: int = 0
    batches: int = 0
    vertices: int = 0
    indices: int = 0


def validate(entry, indexed):
    """Accept only reviewed, nonempty shapes. Reject unmodeled tags and offsets."""
    t = natural(entry.tag)
    v, i = natural(entry.vertices), natural(entry.indices)
    if natural(entry.texture) > MAX_BASE or min(v, i) == 0:
        raise ValueError("invalid texture or empty record")
    if indexed:
        if entry.declared is not None or t in (1, 6, 0x47):
            if entry.declared is None or natural(entry.declared) != v:
                raise ValueError("unverified indexed vertex declaration")
        if v > BATCH:
            raise ValueError("oversize indexed record would be skipped")
        if t in (0, 7, 8, 0x37):
            valid = i % 3 == 0 and v >= 3
            if t == 0x37:
                valid &= i <= 39 and v <= i//3+2
        elif t in (1, 6):
            valid = (v, i) == (4, 6)
        elif t == 0x47:
            valid = (v, i) == (3, 3)
        elif t == 2:
            valid = v % 4 == 0 and i == 6*(v//4)
        elif t == 3:
            valid = v % 2 == 0 and i == v
        elif t == 4:
            valid = v % 3 == 0 and i == v
        else:
            raise ValueError("unreviewed indexed tag")
    else:
        if entry.declared is not None:
            raise ValueError("expanded queue has no vertex declaration")
        # Tags 0 and 4 expand a separate source record into a quad.
        valid = (v, i) == {0: (4, 6), 1: (3, 3), 2: (4, 6), 3: (2, 2), 4: (4, 6)}.get(t)
    if not valid:
        raise ValueError("inconsistent primitive counts")
    if indexed and t in (0x37, 4):
        if entry.source is not None:
            raise ValueError("expected pointer-backed record without pointer data")
    elif natural(entry.source) > MAX_BASE:
        raise ValueError("signed source overflow")
    if indexed and t in (0, 7):
        if natural(entry.part) > MAX_BASE:
            raise ValueError("signed part overflow")
    elif entry.part is not None:
        raise ValueError("unexpected part")


def measure(entries, *, indexed):
    """Measure one queue in its actual consumption order, after sorting."""
    if type(indexed) is not bool:
        raise ValueError("queue required")
    previous = None
    batches = vertices = indices = max_v = max_i = count = 0
    for count, entry in enumerate(entries, 1):
        if count > RECORDS:
            raise ValueError("queue record overflow")
        validate(entry, indexed)
        if entry.texture != previous or (indexed and vertices+entry.vertices > BATCH):
            batches += 1
            vertices = indices = 0
        previous = entry.texture
        vertices += entry.vertices
        indices += entry.indices
        if indices > WORDS or vertices > WORDS:
            raise ValueError("batch exceeds word storage or address range")
        max_v = max(max_v, vertices)
        max_i = max(max_i, indices)
    return Peak(count, batches, max_v, max_i)
