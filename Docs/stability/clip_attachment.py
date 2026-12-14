"""December attachment scratch comparison. Only summary counts leave the reader."""
from hashlib import sha256
from math import isfinite, sqrt
import re
from struct import Struct, pack, unpack_from

from .clip_projection import f32
from .clip_selection import ROOT_MEMBER, MEMBER
from .ssm_counts import prepare, source


SIZE_SCRIPT = '31c36b1150025d58370634e933f4b95196f50f60209d9b0d577c8e42e3586f6b'


def initial_scale(draw):
    """00418E90, 0044EB92 and 00449F76 with nearest 24-bit operations."""
    if not 0 <= draw <= 32767:
        raise ValueError('Expected 15-bit draw')
    return f32(f32(90+f32(40*f32(draw/32767)))/100)


def size_report(archive, manifest):
    name = 'Dinosaurs.sss'
    if (archive.namelist().count(name) != 1 or manifest.get(name, '').lower() != SIZE_SCRIPT
            or manifest.get('Home/models/animals/gastonia.SSM', '').lower() != ROOT_MEMBER):
        raise ValueError('Review candidate parent and size script')
    data = archive.read(name)
    if sha256(data).hexdigest() != SIZE_SCRIPT:
        raise ValueError('Different size script')
    blocks = re.findall(rb'(?im)^object\s+gastonia:herbivore\s*\{([^{}]*)\}', data)
    if len(blocks) != 1 or re.findall(rb'(?im)^\s*set\s+size\s+"([^"]+)"', blocks[0]) != [
            b':'.join([b'00090:00130']*4)]:
        raise ValueError('Review parent size ranges')
    # Outward bounds from EVE_ATTACHMENT.md. Only the positive X case
    # intersects the initial scale range. A later write breaks this test.
    scales = [initial_scale(i) for i in range(32768)]
    matches = sum(1.22673 <= x <= 1.31978 for x in scales)
    kx = 1599101824
    dimensions = [d for d in range(kx-128, kx+129) if f32(d-1) == kx]
    return (f'Conditional Gastonia initial scale {min(scales):.8f}..{max(scales):.8f}, '
            f'{matches}/{len(scales)} draws inside the rounded positive X interval, '
            f'child +22C {min(dimensions):08X}..{max(dimensions):08X}')


def anchor(point):
    """Negate the loader's (-Y, Z, X) before storing the frame record."""
    x, y, z = point
    return y, -z, -x


def squared(a, b, rounded, *, length=False):
    x, y, z = (rounded(u-v) for u, v in zip(a, b))
    if length:  # 0051CC9D sums Z and Y first. 0051C7A0 starts with X and Y.
        x, z = z, x
    return rounded(rounded(rounded(x*x)+rounded(y*y))+rounded(z*z))


def endpoints(group, columns):
    """0051C60D..81B chooses the nearer shared vertex in frame zero."""
    first, second = map(set, group)
    if len(first) != 3 or len(second) != 3 or len(first & second) != 2:
        raise ValueError('Unexpected attachment topology')
    v, = first-second
    a, b = sorted(first & second)
    origin = anchor(columns[v][0])
    choices = set()
    for rounded in (float, f32):
        da, db = (squared(origin, anchor(columns[j][0]), rounded) for j in (a, b))
        if not isfinite(da+db) or da == db:
            raise ValueError('Ambiguous attachment order')
        choices.add((a, b) if da < db else (b, a))
    if len(choices) != 1:
        raise ValueError('Precision-sensitive attachment order')
    return choices.pop()


def records(data, group_names=None):
    _, invalid, faces, cursor = source(data)
    flags = []
    sizes, extra, groups = prepare(data, faces, cursor, group_flags=flags, group_names=group_names)
    if invalid or extra:
        raise ValueError('Review attachment preparation')
    kind, _, nv, _, skins, frames, _, ng, _ = unpack_from('<9h', data, 4)
    c = source(data)[3]
    for _ in range(skins):
        c.take(4)
        c.name()
    vertex = Struct('<3f' if kind == 1 else '<3h')
    rows = []
    for _ in range(frames):
        c.take(8)
        c.name()
        c.take(ng)
        points = vertex.iter_unpack(c.take(nv*vertex.size))
        rows.append(list(points) if kind == 1 else
                    [tuple(v/64 for v in point) for point in points])
    # Keep the first representative of each all-frame equivalence class.
    columns = list(dict.fromkeys(zip(*rows)))
    if len(columns) != sizes[0]:
        raise ValueError('Different attachment remap')
    for index, (flag, group) in enumerate(zip(flags, groups)):
        if flag & 8 and len(group) == 2:
            a, b = endpoints(group, columns)
            for frame, (near, far) in enumerate(zip(columns[a], columns[b])):
                yield index, frame, anchor(near), anchor(far)


def attachment_report(archive, manifest, captured):
    desired = tuple(captured(addr, 12) for addr in (0x7AEAF0, 0x7AE440, 0x7AE400))
    if any(len(v) != 12 for v in desired):
        raise ValueError('Incomplete attachment scratch')
    names = [n for n in manifest if n.lower().endswith('.ssm')]
    listed = [n for n in archive.namelist() if n.lower().endswith('.ssm')]
    if len(names) != 113 or sorted(names) != sorted(listed):
        raise ValueError('Review December attachment census')
    keys = [captured(a, 8).split(b'\0', 1)[0].lower() for a in (0x5EDA04, 0x5ED9FC)]
    global_scale, = unpack_from('<f', captured(0x5ED758, 4))
    if keys != [b'normal', b'camera'] or global_scale != 16:
        raise ValueError('Review December binding defaults')
    local, joint = [], []
    tags = total = 0
    candidates = {ROOT_MEMBER: [], MEMBER: []}
    for name in names:
        data = archive.read(name)
        digest = sha256(data).hexdigest()
        if digest != manifest[name].lower():
            raise ValueError('Attachment archive hash mismatch')
        group_names = []
        for group, frame, near, far in records(data, group_names):
            tags += int(frame == 0)
            total += 1
            first, second = pack('<3f', *near), pack('<3f', *far)
            if first == desired[0]:
                local.append(digest)
            if (first, second) == desired[1:]:
                joint.append(digest)
            if digest in candidates:
                candidates[digest].append((group, first, second))
                if any(f32(sqrt(squared(near, far, r, length=True))) != 1 for r in (f32, float)):
                    raise ValueError('Review candidate length')
        if digest in candidates:
            hits = [[i for i, g in enumerate(group_names) if g.lower() == k] for k in keys]
            if hits != ([[2], []] if digest == ROOT_MEMBER else [[0], []]):
                raise ValueError('Review candidate binding keys')
    for digest, group, count in ((ROOT_MEMBER, 2, 171), (MEMBER, 0, 1)):
        rows = candidates[digest]
        if len(rows) != count or len(set(rows)) != 1 or rows[0][0] != group:
            raise ValueError('Review candidate attachment frames')
    _, near, far = candidates[ROOT_MEMBER][0]
    return [
        f'Attachment census: {len(names)} members, {tags} groups, {total} frame records',
        size_report(archive, manifest),
        f'005ED758 at fault {global_scale}, unique Normal groups 2 and 0, no Camera group',
        f'007AEAF0 near matches: {len(local)}, unique predicted child: {local == [MEMBER]}',
        f'007AE440 and 007AE400 joint matches: {len(joint)}, outside pair: '
        f'{len(joint) == 1 and joint[0] not in candidates}',
        f'Constant root endpoints (171 frames), near matches 007AE440: {near == desired[1]}, '
        f'far matches 007AE400: {far == desired[2]}',
        'Root and child frame +24 predicted lengths all 1.0. Scratch ownership unknown.'
    ]
