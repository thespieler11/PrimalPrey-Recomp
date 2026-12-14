"""A forward, table-constrained December pose. No asset or process writes."""
from hashlib import sha256
from itertools import product
from math import atan2, cos, sin, sqrt
from struct import pack, unpack

from .clip_attachment import anchor, endpoints, initial_scale
from .clip_dispatch import receiver_terms
from .clip_grid import grid_fits
from .clip_parent import blend, face_frame, rounded_cross, scaled_quarter_wave, transitions
from .clip_projection import f32, signed_low
from .clip_replay import POINTS, first_ordinal_read
from .clip_selection import (MEMBER, ROOT_MEMBER, projected, root_geometry, selected_group,
                             sub, verified_member)
from .clip_stream import compose, scratch, transform
from .clip_tail import corner_sources
from .clip_tuples import reuse_report, tuple_report
from .ssm_counts import Cursor, prepare, source


IDENTITY = ((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (0, 0, 0, 1))


def translation(t):
    return IDENTITY[:3]+((*t, 1),)


def tick(angle, multiplier, bias):
    """005BA890 paired lookup, integer subtraction after binary32 storage."""
    def word(a):
        return unpack('<I', pack('<f', a))[0]
    return (word(f32(f32(angle)*multiplier)+bias)-word(bias)) & 65535


def sine(table, index):
    q, k = divmod(index % 65536, 16384)
    value = table[16384-k if q & 1 else k]
    return -value if q >= 2 else value


def rotate(table, ticks):
    x, y, z = (sine(table, i) for i in ticks)
    a, b, c = (sine(table, i+16384) for i in ticks)
    rx = ((1, 0, 0, 0), (0, a, -x, 0), (0, x, a, 0), IDENTITY[3])
    ry = ((b, 0, y, 0), (0, 1, 0, 0), (-y, 0, b, 0), IDENTITY[3])
    rz = ((c, -z, 0, 0), (z, c, 0, 0), (0, 0, 1, 0), IDENTITY[3])
    return compose(compose(rz, rx), ry)


def group_angles(edge, normal):
    """0051CCDA..0051CDB7. Approximate x87 transcendentals with host math."""
    x, y, z = edge
    u, v, w = normal
    length = f32(sqrt(f32(f32(f32(u*u)+f32(w*w))+f32(v*v))))
    if not length:
        raise ValueError('Degenerate group normal')
    u, v, w = (f32(a/length) for a in normal)
    yaw = f32(-atan2(x, z))
    c, s = cos(yaw), sin(yaw)
    pitch = f32(-atan2(y, f32(f32(z*c)-f32(x*s))))
    nw = f32(f32(w*c)-f32(u*s))
    nu = f32(f32(w*s)+f32(u*c))
    nv = f32(f32(nw*sin(pitch))+f32(v*cos(pitch)))
    # 00501A13 changes the first sign before the angle call.
    return -pitch, yaw, f32(-atan2(-nu, nv))


def correction(group, rows, table, constants):
    near, far = endpoints(group, list(zip(*rows)))
    a, b, c = group[0]
    if any(len({r[i] for r in rows}) != 1 for i in (a, b, c)):
        raise ValueError('Nonconstant group reference')
    points = [(-y, z, x) for x, y, z in rows[0]]

    def delta(i, j):
        return tuple(map(f32, sub(points[i], points[j])))

    normal = rounded_cross(delta(b, a), delta(c, b))
    angles = group_angles(delta(far, near), normal)
    ids = tuple(tick(v, *constants) for v in angles)
    if ids != (0, 49152, 0):
        raise ValueError('Review group rotation')
    return translation(anchor(rows[0][near])), tuple(zip(*rotate(table, ids)))


def model(table, reference, scale, ticks, shift):
    origin, transposed = reference
    scaling = tuple(tuple(scale*x for x in r) for r in IDENTITY[:3])+(IDENTITY[3],)
    first = compose(compose(origin, transposed), scaling)
    return compose(first, compose(rotate(table, ticks), translation(shift)))


def attachment(face, first, second):
    a, b, c = face
    edge, = blend([c], [b], first)
    origin, = blend([edge], [a], second)
    return tuple(tuple(x/16 for x in r)+(0.,) for r in face_frame(a, b, c))+((*origin, 1.),)


def extent(points, marks):
    axes = list(zip(*(points[i] for i in marks)))
    return tuple(map(min, axes))+tuple(map(max, axes))


def nearby(table, reference, ticks, shift, geometry, marks, box):
    """One step either way or zero on each of four discrete controls."""
    for x, y, z, draw in product((-1, 0, 1), repeat=4):
        trial = tuple(i+j for i, j in zip(ticks, (x, y, z)))
        matrix = model(table, reference, 16*initial_scale(30573+draw), trial, shift)
        if extent([transform(p, matrix) for p in geometry], marks) == box:
            yield x, y, z, draw


def group_data(archive, manifest, digest, tracks=None):
    data = verified_member(archive, manifest, digest)
    _, _, faces, cursor = source(data)
    return prepare(data, faces, cursor, tracks=tracks)[2]


def matching_scales(corners, terms, axis, candidates):
    target = tuple(p[axis] for p in POINTS)
    return [k for k in candidates
            if tuple(projected(p, terms, (k, k))[axis] for p in corners) == target]


def occurrences(data, scale):
    """Both selected scales have a 128-wide ULP and odd significand."""
    if not 2**30 < scale < 2**31 or scale % 256 != 128:
        raise ValueError('Review scale spacing')
    tail = pack('<I', scale)[1:]
    pos = 0
    while (pos := data.find(tail, pos+1)) != -1:
        if 0x42 <= data[pos-1] <= 0xC0:
            yield pos-1


def texture_control(data, x, y):
    """Top level only. Follow Native/assets.hpp. No image export."""
    c = Cursor(data)

    def dword():
        return unpack('<I', c.take(4))[0]

    def tags(n):
        for _ in range(n):
            c.name()
            c.name()

    def pairs(raw):
        xs = set(occurrences(raw, x))
        return sum(i+4 in xs for i in occurrences(raw, y))

    if c.take(4) != b'STEX' or dword() != 1:
        raise ValueError('Review texture version')
    c.take(8)
    width, height, levels, _, count, regions = (dword() for _ in range(6))
    if c.take(4) != b'STEX' or not 1 <= levels <= 16:
        raise ValueError('Review texture header')
    tags(count)
    for _ in range(regions):
        c.take(2)
        n, t = c.count(), c.count()
        c.take(8*n)
        tags(t)
    fmt = c.name()
    if fmt in (b'555', b'5551'):
        # Packed bytes are included in the unmodified archive scan.
        return 0, 0, 0, 0
    if fmt not in (b'888', b'8888') or (dword(), dword()) != (width, height):
        raise ValueError('Review texture layout')
    c.take(1104)
    tags(c.count())
    if (dword(), dword(), dword()) != (width, height, width*3):
        raise ValueError('Review texture stride')
    c.take(16)
    offset, alpha = dword(), dword()
    c.take(36*(levels-1))
    if offset != c.pos:
        raise ValueError('Review color offset')
    size = width*height
    pixels = c.take(size*3)
    swap = bytearray(len(pixels))
    for i in range(3):
        swap[i::3] = pixels[2-i::3]
    total = pairs(swap)
    if fmt == b'8888':
        if alpha != c.pos:
            raise ValueError('Review mask offset')
        mask = c.take(size)
        for source_bytes in (pixels, swap):
            out = bytearray(size*4)
            for i in range(3):
                out[i::4] = source_bytes[i::3]
            out[3::4] = mask
            total += pairs(out)
    return 1, int(fmt == b'8888'), size, total


def archive_control(archive, manifest, x, y):
    """Search each decompressed member at every byte alignment. Return only counts."""
    if len(manifest) != 1063 or sorted(archive.namelist()) != sorted(manifest):
        raise ValueError('Different original member list')
    size = nx = ny = pairs = 0
    textures = []
    for name, digest in manifest.items():
        data = archive.read(name)
        if sha256(data).hexdigest() != digest.lower():
            raise ValueError('Different original member')
        size += len(data)
        xs, ys = set(occurrences(data, x)), set(occurrences(data, y))
        nx += len(xs)
        ny += len(ys)
        pairs += sum(i+4 in xs for i in ys)
        if name.lower().endswith('.stx'):
            textures.append(texture_control(data, x, y))
    decoded, masked, pixels, hits = map(sum, zip(*textures))
    yield (f'Pose raw dimension candidates across {len(manifest)} verified members, '
           f'{size} bytes, X {nx}, Y {ny}, consecutive Y then X {pairs}')
    yield (f'Pose top-level RGB swaps {decoded}/{len(textures)}, pixels {pixels}, '
           f'raw mask interleaves in both orders {masked}, combined pairs {hits}')


def upper_faces(faces, pairs, offset, bound):
    """Independent X decisions per triangle, ignoring any earlier termination."""
    hits = []
    for j, face in enumerate(faces, offset):
        hit = first_ordinal_read([pairs[i][0] for i in face], bound)
        if hit:
            hits.append((j, *hit))
    return hits


def width_bands(faces, magnitude, *, maximum=2**31-1, bound=127, offset=592, negate=False):
    """Partition increasing input keys using a monotone X magnitude below 2**32.

    Values below, at, above the inclusive bound and past the sign bit are
    sufficient. Two endpoints strictly above the bound reject. An upper
    crossing fixes their order, including the tie at the bound.
    """
    vertices = sorted({v for f in faces for v in f})
    cuts = {1, maximum+1}
    # For negative scale, zero becomes negative at magnitude 1. INT_MIN is
    # still negative. Larger magnitudes wrap into descending positive X.
    limits = ((1, 2**31+1, 2**32-bound, 2**32-bound+1) if negate
              else (bound, bound+1, 2**31))
    for v in vertices:
        for limit in limits:
            low, high = 1, maximum+1
            while low < high:
                mid = (low+high)//2
                if magnitude(v, mid) >= limit:
                    high = mid
                else:
                    low = mid+1
            cuts.add(low)
    cuts = sorted(cuts)
    for start, stop in zip(cuts, cuts[1:]):
        sign = -1 if negate else 1
        pairs = {v: (signed_low(sign*magnitude(v, start)), 0) for v in vertices}
        hits = upper_faces(faces, pairs, offset, bound)
        yield start, stop-1, hits, {v for v in vertices if pairs[v][0] < 0}


def intervals(spans):
    result = []
    for start, end in spans:
        if result and result[-1][1]+1 == start:
            result[-1] = result[-1][0], end
        else:
            result.append((start, end))
    return result


def axis_controls(emitted, root_pairs, child_faces, positions, terms, scales):
    """Keep the 64-wide target, geometry and caller slot convention fixed."""
    if len(emitted) != 592 or len(child_faces) != 36:
        raise ValueError('Unexpected face partition')
    if upper_faces(emitted, root_pairs, 0, 127):
        raise ValueError('Earlier root upper edge under the fitted pose')
    x, y = scales
    for a, b in ((63, 63), (63, y), (x, 63), (x, y)):
        pairs = [projected(p, terms, (a, b)) for p in positions]
        hits = upper_faces(child_faces, pairs, len(emitted), 127)
        coordinates = [pairs[i] for i in child_faces[16]]
        agreements = [sum(p[k] == q[k] for p, q in zip(coordinates, POINTS)) for k in (0, 1)]
        first = 'none' if not hits else f'{hits[0][0]} edge {hits[0][1]} at {hits[0][2]:08X}'
        yield (f'Axis scales {a}/{b}, matching components X/Y {agreements}, '
               f'upper X faces {len(hits)}/628, first {first}')
    yield f'Axis independent upper X ordinals for the fitted scales {[j for j, _, _ in hits]}'

    def raw_x(v, width):
        return projected(positions[v], terms, (f32(width-1), 63))[0] & 0xFFFFFFFF

    bands = list(width_bands(child_faces, raw_x))
    same_site = intervals((a, b) for a, b, h, _ in bands if h and h[0] == (608, 2, 0x528DCA))
    only_18 = intervals((a, b) for a, b, _, negative in bands if negative == {18})
    any_hit = intervals((a, b) for a, b, h, _ in bands if h)
    yield f'Axis positive raw widths, {len(bands)} bands, any upper X {any_hit}'
    yield f'Axis first 608 edge 2 at 00528DCA {same_site}, only ID 18 negative {only_18}'
    # For raw width w <= 0 use key k = 1-w, with the sign applied after
    # truncation. Round-to-nearest is symmetric and the maximum is clamped.
    neg = list(width_bands(child_faces, lambda v, k: raw_x(v, k+1),
                           maximum=2**31+1, negate=True))
    any_neg = intervals((1-b, 1-a) for a, b, h, _ in reversed(neg) if h)
    same_neg = intervals((1-b, 1-a) for a, b, h, _ in reversed(neg)
                         if h and h[0] == (608, 2, 0x528DCA))
    yield (f'Axis nonpositive raw widths, {len(neg)} bands, any upper X {any_neg}, '
           f'first 608 edge 2 at 00528DCA {same_neg}')
    used = sorted({v for face in child_faces for v in face})
    # Cross-check the sign transformation against direct signed projection.
    samples = total = 0
    for rows, positive in ((bands, True), (neg, False)):
        for a, b, expected, below in rows:
            total += b-a+1
            for key in {a, b, (a+b)//2}:
                w = key if positive else 1-key
                direct = {i: projected(positions[i], terms, (f32(w-1), y)) for i in used}
                if (upper_faces(child_faces, direct, 592, 127) != expected
                        or {i for i in used if direct[i][0] < 0} != below):
                    raise ValueError('Signed projection differs from the X partition')
                samples += 1
    if total != 2**32:
        raise ValueError('Incomplete signed dimension partition')
    yield f'Axis direct signed checks at endpoints and midpoints {samples}'
    negative = [v for v in used if pairs[v][0] < 0]
    yield (f'Axis fitted negative IDs {negative}, ID 18 unsigned X {pairs[18][0] & 0xFFFFFFFF}, '
           f'signed {pairs[18][0]}, minimum used child Y {min(pairs[i][1] for i in used)}')


def pose_report(archive, manifest, captured, copy, box, previous, prediction, dump, ranges):
    table = scaled_quarter_wave(captured, 1)
    constants = tuple(unpack('<f', captured(a, 4))[0] for a in (0x7AE144, 0x7AE180))
    if (constants != (40.7436637878418, 49152.)
            or unpack('<II', captured(0x7AE160, 8)) != (0x80000000, 0)):
        raise ValueError('Review angle indexing')
    faces, rows = root_geometry(archive, manifest)
    tracks = []
    groups = group_data(archive, manifest, ROOT_MEMBER, tracks)
    emitted = groups[0]+groups[1]+groups[3]
    marks = {i for face in emitted for i in face}
    points, child_faces = selected_group(archive, manifest)
    child_group = group_data(archive, manifest, MEMBER)[0]
    if ((26, 27) not in transitions(tracks, len(rows))[0]
            or (len(emitted), len(marks), len(child_faces)) != (592, 337, 36)):
        raise ValueError('Review pose selection')
    root_ref = correction(groups[2], rows, table, constants)
    child_ref = correction(child_group, [points], table, constants)

    def matrix(address):
        return tuple(unpack('<4f', captured(address+16*i, 16)) for i in range(4))

    local = model(table, child_ref, 16, (8892, -22968, 23069), matrix(0x7AE9C0)[3][:3])
    if (child_ref[1] != matrix(0x7AEA80)
            or rotate(table, (8892, -22968, 23069)) != matrix(0x7AEA00)
            or local != scratch(captured)):
        raise ValueError('Angle lookup failed the child scratch control')
    yield 'Two group corrections (0,49152,0), child rotation and full local matrix match'

    # Synthetic parameters fitted to this incident, never recovered object fields.
    ticks = (1135, 19145, -1820)
    shift = (4118.11669921875, 1662.5167236328125, 4786.68212890625)
    parent = model(table, root_ref, 16*initial_scale(30573), ticks, shift)
    geometry = [(-y, z, x) for x, y, z in blend(rows[26], rows[27], 0.71646)]
    world = [transform(p, parent) for p in geometry]
    extrema = extent(world, marks)
    if extrema != box:
        raise ValueError('Root missed a saved endpoint')
    terms = receiver_terms(copy, captured, extrema)
    if terms is None:
        raise ValueError('No matching projection from box and saved receiver context')
    root_pairs = {i: projected(world[i], terms, (63, 63)) for i in marks}
    matches = [j for j, f in enumerate(emitted) if tuple(root_pairs[i] for i in f) == previous]
    if matches != [591]:
        raise ValueError('Older polygon mismatch')
    yield 'Pose 26 to 27 at 0.71646, draw 30573, 6/6 box endpoints exact, older polygon only at 591'
    controls = list(nearby(table, root_ref, ticks, shift, geometry, marks, box))
    yield f'Pose exact boxes among neighboring angles and draws at fixed fraction and shift {len(controls)}/81'

    face = [geometry[i] for i in faces[20]]
    link = attachment(face, 5610/32767, 4038/32767)
    combined = compose(local, compose(link, parent))
    positions = [transform((-y, z, x), combined) for x, y, z in points]
    used = {i for face in child_faces for i in face}
    if (len(points)-1 not in used or tuple(341+i for i in child_faces[16]) != (357, 358, 359)
            or any(not box[j] < positions[i][j] < box[j+3] for i in used for j in range(3))
            or positions[-1][::2] != prediction[:2]):
        raise ValueError('Child changed box or missed final source')
    corners = [positions[i] for i in child_faces[16]]
    xs = matching_scales(corners, terms, 0, corner_sources(box, terms, prediction))
    ys = matching_scales(corners, terms, 1, grid_fits(1, False, 18))
    if xs != [1599101824] or ys != [1280791424]:
        raise ValueError('Review scale selection for this pose')
    yield f'Pose rounded scales matching all three corners on each axis X {xs}, Y {ys}'
    pairs = [projected(p, terms, (xs[0], ys[0])) for p in positions]
    if (tuple(pairs[i] for i in child_faces[16]) != POINTS or pairs[-1][0] != 0x7E5A6880
            or any(min(pairs[i][0] for i in f) <= 127 and max(pairs[i][0] for i in f) >= 0
                   for f in child_faces[:16])):
        raise ValueError('Child projection or earlier rejection mismatch')
    normal = [v for i in used for v in projected(positions[i], terms, (63, 63))]
    if not 0 <= min(normal) <= max(normal) <= 124:
        raise ValueError('Ordinary projection outside expected interval')
    yield ('Pose rejects 592..607 in X, matches 608 in 6/6 components, final source X/Z '
           f'and last X word agree. Ordinary 64x64 child range {min(normal)}..{max(normal)}')
    yield from tuple_report(archive, manifest, dump, ranges, pairs, POINTS)
    yield from axis_controls(emitted, root_pairs, child_faces, positions, terms, (xs[0], ys[0]))
    yield from archive_control(archive, manifest, xs[0], ys[0])
    yield from reuse_report(archive, manifest)
    yield 'Assumes two visits, modeled groups, fitted pose, saved receiver context and unequal child scales.'
