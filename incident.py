"""Read-only reconstruction of the 13 Dec incident. No executable is started."""
import argparse
import difflib
import json
import math
from pathlib import Path
import struct
import zipfile
from baseline import BUILD, GAME, LAB, EXE, check, digest, inventory

INCIDENT = LAB / 'incidents' / '20261213-161014'
DUMP_HASH = '009A7C6281A3D1E26BB572E3E915C0EA35CB80ADDFB37E23556AEDD981159858'


def check_frames(regs, captured, image, base):
    """Check this build's hand-decoded frames, not a general x86 unwinder."""
    # In the pinned PE, .text RVA and raw file offset both start at 0x1000.
    def code(va, size):
        return image[va-base:va-base+size]

    def word(va):
        return struct.unpack('<I', captured(va, 4))[0]

    ip, sp = regs['EIP'], regs['ESP']
    if base != 0x400000 or ip != 0x528DCA or digest(image) != BUILD:
        raise ValueError('Frame analysis requires the incident build and address')
    if captured(ip-128, 256) != code(ip-128, 256):
        raise ValueError('Captured code differs from archive')
    print('256 captured code bytes match the archive')

    # Two frameless routines each save five words. Each RET 8 also
    # removes two arguments. The next two functions use EBP frames.
    edge_return = sp + 5*4
    triangle_return = edge_return + 12 + 5*4
    fill_bp = triangle_return + 12 + 0x68
    loop_bp = word(fill_bp)
    for slot, expected, dest in ((edge_return, 0x528F0D, 0x528CB0),
                                 (triangle_return, 0x529473, 0x528E70),
                                 (fill_bp+4, 0x529A65, 0x529457)):
        ret = word(slot)
        opcode, disp = struct.unpack('<Bi', code(ret-5, 5))
        if ret != expected or opcode != 0xE8 or ret+disp != dest:
            raise ValueError(f'Unexpected call at return slot {slot:08X}')
        print(f'[{slot:08X}] return {ret:08X}, direct call to {dest:08X}')

    # The second edge uses adjacent pointer slots in its caller. The
    # callee overwrote both argument words, so reconstruct their addresses.
    left = triangle_return + 4
    right = left + 4
    index = word(fill_bp-0x68)  # EDI saved on entry to the byte span fill
    offset = word(loop_bp-4)
    vertices = word(fill_bp+8)
    if (word(sp+0x18) != 1 or regs['ECX'] != left or word(left) != vertices+8
            or word(right) != 0x792D68 or right+4 != fill_bp-0x68
            or word(right+4) != regs['EDX'] or offset != 12*index
            or vertices != loop_bp-0x2C or word(loop_bp+4) != 0x512AEC):
        raise ValueError('Endpoint slots or loop context disagree')
    print(f'Endpoint slots {left:08X} -> {word(left):08X}, {right:08X} -> {word(right):08X}')
    print(f'[{right+4:08X}] saved EDI = {index} = fault address, loop offset {offset:#x}')
    points = list(struct.iter_unpack('<ii', captured(vertices, 32)))
    print('Signed endpoint pairs', points)
    # Replay the lower-bound clip using x86 ADD (wrap before SAR).
    # The three scratch pairs rotate as each midpoint replaces a bound.
    lo, hi = points[2], points[1]
    for step in range(1, 34):
        mid = tuple(((a+b+2**31) % 2**32 - 2**31) >> 1 for a, b in zip(lo, hi))
        if mid[0] == 0:
            break
        if mid[0] < 0:
            lo = mid
        else:
            hi = mid
    else:
        raise ValueError('Lower-bound replay did not converge')
    for addr, pair in ((0x792DA0, lo), (0x792D58, hi), (word(right), mid)):
        if captured(addr, 8) != struct.pack('<ii', *pair):
            raise ValueError(f'Clip replay mismatch at {addr:08X}')
    print(f'Clip replay matched all three pairs after {step} midpoints, result {mid}')
    return loop_bp, index, points[:3]


def hunt_globals(parser, word):
    """Compare published objects to the active hunt without following any pointer."""
    def optional(address):
        try:
            return word(address)
        except ValueError:
            return None

    def relation(label, expected, actual):
        if expected is None or actual is None:
            return f'{label} unavailable'
        if not expected or not actual:
            return f'{label} includes null'
        return f'{label} ' + ('matches' if actual == expected else 'differs')

    display = optional(0x1AFC80)
    yield relation('Published parser vs hunt', parser, optional(0x78EFD8))
    yield relation('Published display vs hunt', display, optional(0x78EFD4))
    if optional(0x78F238) == 0x2C:
        yield relation('Display setup packet vs hunt', display, optional(0x78F240))
    for address in (0x78F29C, 0x78F2A0):
        value = optional(address)
        state = {None: 'unavailable', 0: 'clear', 1: 'set'}.get(value, 'unexpected value')
        yield f'Display flag {address:08X} {state}'


def upper_history(word):
    """Check surviving global coordinates before the December faulting read."""
    def values(*addresses):
        try:
            return tuple((word(va)+2**31) % 2**32 - 2**31 for va in addresses)
        except ValueError:
            return None

    def midpoint(a, b):
        return ((a+b+2**31) % 2**32 - 2**31) >> 1

    lines = []
    # The current edge wrote the clipped X = 0 to the initial low slot.
    # The high and midpoint slots still precede this invocation.
    x = values(0x792D60, 0x792D48, 0x792D90)
    if x is None or x[0] != 0:
        lines.append('Upper X scratch missing or inconsistent with current low X')
    elif x[1:] == (0, 0):
        lines.append('Both surviving upper X words zero, excludes a prior completed positive-limit X clip')
    elif max(x[1:]) > 0:
        # The overwritten coordinate may have been either endpoint or
        # the last midpoint. Equality always preserves the initial high.
        a, b = x[1:]
        candidates = {a, b, midpoint(a, b)}.intersection((31, 63, 127))
        lines.append(f'Prior upper X activity indicated by high/mid slots {x[1:]}, '
                     f'candidate standard 2x limits {sorted(candidates)}, timing unknown')
    else:
        lines.append(f'Upper X slots {x[1:]} conflict with zero-fill or completed positive-limit clips')

    # On equality the midpoint can be stale. Otherwise the final three
    # slots hold a lower endpoint, the exact limit and a higher endpoint.
    y = values(0x792D54, 0x792D7C, 0x792D84)
    if y is None:
        lines.append('Upper Y scratch missing')
    elif y == (0, 0, 0):
        lines.append('Upper Y words zero, excludes a prior completed positive-limit Y clip')
    else:
        lo, mid, hi = sorted(y)
        limits = set()
        if 0 <= y[0] <= y[1] and y[1] > 0:
            limits.add(y[1])
        if 0 < mid < hi and midpoint(lo, hi) == mid:
            limits.add(mid)
        lines.append(f'Upper Y slots {y}, possible last positive limits {sorted(limits)}')
        if not limits.intersection((31, 63, 127)):
            lines.append('No standard 2x limit fits, review scratch history and renderer')
        if max(y) > 124 or min(y) < 0:
            lines.append('Outside the 0..124 envelope for ordinary 2x sizes and truncation')
    return lines


DECEMBER_PREVIOUS = ((26, 74), (25, 74), (34, 75))


def prior_span(fill, rows, sample):
    """Check the last loop iteration if the published polygon ran on 128 rows.

    Return a contradiction only under the standard square, consecutive-fill
    assumptions. A sentinel pair is possible because +4008 persists across faces.
    These are arithmetic checks on stack words, never memory addresses to follow.
    """
    if rows != 128:
        return 'Last row check needs the 128-row spill', None
    after, start, right, left = (sample(fill-offset) for offset in (0x14, 0xC, 8, 4))
    if None in (after, start, right, left):
        return 'Last row locals unavailable', None
    row = (start-left) & 0xFFFFFFFF
    stride = (after-row) & 0xFFFFFFFF
    if stride != 128 or row % 8:
        return f'Last row conflicts with aligned 128-wide target (inferred stride {stride})', False
    if (left, right) == (30, 34):
        return 'Last row matches X 30..33 at Y 75, no earlier accepted row above 75', True
    if (left, right) == (0x7FFFFFFF, 0x80000000):
        return 'Last row untouched, an earlier accepted row above 75 is required', True
    return 'Last row extrema conflict with the published polygon on the 128-wide target', False


def prior_polygon(regs, loop_bp, index, word):
    """Read optional December stack evidence without attributing stale points by default."""
    sp, receiver = regs['ESP'], regs['EAX']
    fill = sp + 0xA8
    polygon = fill - 0x54

    def sample(address):
        try:
            return word(address)
        except ValueError:
            return None

    if loop_bp != sp + 0xF0 or sample(fill) != loop_bp:
        return ['Loop frame mismatch, previous face unknown'], None
    result = []
    rows = sample(loop_bp - 8)
    if rows is not None:
        result.append(f'Rasterizer +4020 spill [{loop_bp-8:08X}] = {rows:08X}')
        if rows in (32, 64, 128):
            result.append(f'If standard square setters, size {rows//2}, X and Y limits {rows-1}')
        else:
            result.append('Outside standard doubled heights, check binding and setter assumptions')
    if not index:
        return result, None
    # EDI and ESI saved on entry to edge two are the first edge output
    # count and output cursor. Verify both before reading the reused buffer.
    if any(sample(addr) != expected for addr, expected in (
            (sp+0x14, 0x528F0D), (sp, 0), (sp+4, polygon), (sp+8, receiver),
            (sp+12, loop_bp-0x1C), (sp+16, receiver), (fill-0x64, receiver),
            (fill-0x5C, receiver), (fill-0x68, index))):
        return result + ['First edge saves absent or inconsistent, previous polygon unknown'], None
    # A fifth output pushes the closing copy onto the old conversion
    # return. Five outputs force the first (thus closing) X to zero.
    closing_x = sample(polygon+5*8)
    if closing_x is not None and closing_x != 0:
        result.append('001AF7D0 nonzero excludes a polygon overwrite of the nested return')
    count, end = sample(fill-0x58), sample(fill-0x10)
    if count is None or end is None:
        return result + ['Previous polygon counters unavailable'], None
    result.append(f'Prior output count and final scan cursor = {count}, {end}')
    if count != end or count > 5:
        return result + ['Review counters before assigning prior points'], None
    rejected = count == 0
    if rejected:
        result.append(f'Face {index-1} candidate fully rejected in X, scratch may be older')
        result.append('With two visits and an ordinary root, the child must start before 608')
    words = [sample(polygon+4*i) for i in range(8)]
    if None in words or words[:2] != words[6:] or not all(0 < x < 2**31 for x in words[::2]):
        return result + ['Missing closure or nonpositive X, prior inputs unknown'], None
    signed = [x if x < 2**31 else x-2**32 for x in words]
    b, c, a = zip(signed[:6:2], signed[1:6:2])
    published = index == 608 and (a, b, c) == DECEMBER_PREVIOUS
    if count not in (0, 3):
        if published:
            result.append('Count conflicts with three distinct positive X values and no upper copies')
        return result + ['No three-point reconstruction'], None
    if rows in (32, 64, 128) and max(a[0], b[0], c[0]) >= rows-1:
        return result + ['Prior X conflicts with standard square target and no earlier upper copy'], None
    if published:
        message, matches = prior_span(fill, rows, sample)
        result.append(message)
        if matches is False:
            return result + ['Withholding common-scale comparison for prior polygon'], None
    if rejected:
        # Empty calls copy the first pair onto itself. They also skip the
        # row loop because the preceding fill left minRow > maxRow.
        if not published or rows != 128:
            return result, None
        result.append('If this draw emitted an earlier polygon, the published pairs belong '
                      'to its last nonempty X polygon at or before 606')
        return result, (None, (a, b, c))
    result.append(f'Face {index-1} candidate inputs in gather order {a}, {b}, {c}')
    return result, (index-1, (a, b, c))


GROWTH_FIELD = '001AFBA8 excludes multiple root requests'
GROWTH_ALLOC = '001AFBA4 excludes multiple root requests'


def growth_exclusions(root, following, field, allocation):
    """A second request forces a resize at this root or a later record.

    The two saved values can be stale if no list grew. Only mismatches
    constrain the request count. Do not follow either value.
    """
    evidence = {}
    if field is not None:
        offset = field - (root + 0x84)
        if offset < 0 or offset % 0x230 or offset // 0x230 > following:
            evidence[GROWTH_FIELD] = True
    if allocation == 0:
        evidence[GROWTH_ALLOC] = True
    return evidence


def shadow_slots(caller, root, triangles, word):
    """Optional December frame evidence. A missing or reused slot is inconclusive."""
    # 5128D0's RET 10, then 512E30's three saves, 3C locals and RET 14.
    saved = caller + 0x2B4 + 4 + 0x10
    outer_return = saved + 0x48
    scan = outer_return + 4 + 0x14
    child = caller - 2*60

    def sample(address):
        try:
            return word(address)
        except ValueError:  # Missing from the captured ranges
            return None

    checks = {}
    if sample(outer_return) == 0x50ABA9 and sample(scan+0x50) == 0x50A2F6:
        slot = sample(saved)
        ordinal = sample(scan+0x10)
        # The original root argument at outer_return+4 has been reused.
        if (sample(saved+8) == root == sample(caller-12)
                and ordinal is not None and ordinal < 80
                and sample(scan+0x20) == ordinal*0x230 and root > ordinal*0x230):
            checks['root ordinal'] = ordinal
            base = root - ordinal*0x230
            checks['candidate record base'] = base
            # 50AA7F leaves the resolver's final offset. The root scan
            # reuses +10, +20 and +24, but leaves +14/+18/+1C alone.
            extent = sample(scan+0x1C)
            if (extent is not None and extent % 0x230 == 0
                    and ordinal < extent//0x230 <= 80 and base+extent <= 2**32):
                checks['candidate queue count'] = extent//0x230
                ptr, length_ptr = sample(scan+0x14), sample(scan+0x18)
                if ptr is not None and length_ptr == ptr+4:
                    offset = ptr-0x7C-base
                    if 0 <= offset < extent and offset % 0x230 == 0:
                        checks['candidate last requester'] = offset//0x230
        if sample(saved+8) == root == sample(caller-12):
            # +30 holds the capacity field of the last record with >=2
            # requests. +2C is the result of its last reallocation.
            r = checks.get('root ordinal', 0)
            following = checks.get('candidate queue count', 80) - 1 - r
            requester = checks.get('candidate last requester')
            if requester is not None and requester >= r:
                following = requester - r
            elif (sample(scan+0x14), sample(scan+0x18)) == (root+0x7C, root+0x80):
                following = 0
            checks.update(growth_exclusions(root, following, sample(scan+0x30),
                                            sample(scan+0x2C)))
        if (slot is not None and slot < 56 and sample(saved+4) == slot*0x3C
                and sample(outer_return+0x14) == slot):
            checks['surface slot'] = slot
            size_class = sample(scan+0x24)
            if size_class == (slot >= 8) + (slot >= 24):
                checks['surface class'] = size_class
                checks['candidate table size'] = (64, 32, 16)[size_class]
    # Saved EDI is the parent's loop position, not its resolved child ID.
    # Check the other three saves. The child receiver local is later reused
    # for a span pointer at 0052950E. Never follow a stale pointer here.
    if (sample(child+4) == caller+0x10 and sample(child+8) == caller+0x20
            and sample(child+12) == triangles):
        position = sample(child)
        if position is not None and position < 0x7FFF:
            checks['candidate child list position'] = position
    return checks


def minimum_retained(root, slot, child):
    # At most one newly occupied slot per record preceding this root.
    # A preceding child retained at -2 cannot occupy a new slot in the scan.
    return max(0, slot-root+int(child < root))


def surface_history(root, slot, candidates, sample):
    """Necessary occupancy bound, independent of fresh parent/child append order."""
    if slot is None or not candidates:
        return []
    required = {i: minimum_retained(root, slot, i) for i in candidates}
    result = [f'Minimum preoccupied lower slots by positive child ID (stable scan): {required}']
    later = [i for i, n in required.items() if n == 0]
    result.append(f'If no lower slots were retained, possible positive child IDs: {later}')
    for kind, addr in ((0, 0x792460), (1, 0x5FCE50)):
        raw = sample(addr)
        if raw is not None:
            limit = raw if raw < 2**31 else raw-2**32
            result.append(f'Captured type {kind} refresh threshold: {limit} ms')
    result.append('No retained count inferred from thresholds. Need status and signed elapsed times.')
    return result


def child_scales(checks, parser, word, *, x_axis=None):
    """Test the December one-emitter hypothesis against any captured queue bytes."""
    # The caller has already checked the nested conversion return. A
    # grandchild would have replaced it with the forwarded matrix pointer.
    result = []
    position = checks.get('candidate child list position')
    one_request = checks.get(GROWTH_FIELD) or checks.get(GROWTH_ALLOC)
    if one_request and position not in (None, 0):
        return ['Resolver growth conflicts with positive child position, recheck stack lifetime']
    if one_request:
        result.append('Resolver growth limits the root to one request if nested return is current')
    if one_request or position == 0:
        result.append('If nested return and saves are current, exactly two visits, root and one leaf')
        result.append('Compare the two-visit child candidates from model_counts.py')
    if 'candidate queue count' not in checks:
        return result + ['Queue extent unavailable or inconsistent, no child scale inference']
    base = checks['candidate record base']
    count = checks['candidate queue count']
    root = checks['root ordinal']
    last = checks.get('candidate last requester')

    def sample(address):
        try:
            return word(address)
        except ValueError:
            return None

    # Never follow a pointer from the heap. Check the stack-derived extent
    # against the parser cells and array cookie if any of them are present.
    for addr, expected in ((parser+0x47294, base), (parser+0x47330, count), (base-4, 80)):
        actual = sample(addr)
        if actual is not None and actual != expected:
            return [f'Queue conflict at {addr:08X}, no child scale inference']
    if last is not None and last < root:
        return ['Last requester precedes root, recheck nested residue and queue history']
    if last == root == 0:
        result.append('If current, only record zero requested children. All children are leaves.')
    # Stable nonnegative totals exclude a positive contribution from
    # ID zero (skipped by count) or a recursive visit to the root.
    candidates = [i for i in range(1, count) if i != root]
    if not candidates:
        return ['No positive nonroot ID. Recheck current nested emission.']
    result.extend(surface_history(root, checks.get('surface slot'), candidates, sample))
    from Docs.stability.clip_inverse import fit
    from Docs.stability.clip_axis import source_witness
    fields = {}
    for i in candidates:
        record = base + i*0x230
        fields[i] = sample(record+0x22C), sample(record+0x228)
    if all(pair == (None, None) for pair in fields.values()):
        return result + [f'No X or Y dimension dwords captured for {len(fields)} positive nonroot IDs']
    for single, label in ((True, '24-bit'), (False, 'Exact before X spill')):
        missing = matches = 0
        for i, pair in fields.items():
            if any(raw is not None and fit(axis, raw if raw < 2**31 else raw-2**32, single) is None
                   for axis, raw in enumerate(pair)):
                continue
            if single and x_axis is not None and pair[0] is not None:
                x = pair[0] if pair[0] < 2**31 else pair[0]-2**32
                if source_witness(x_axis, rounded(x-1)) is None:
                    result.append(f'24-bit X source test rules out ID {i} under prepass assumptions')
                    continue
            if None in pair:
                missing += 1
                continue
            matches += 1
            x, y = pair
            result.append(f'{label} scale fit for ID {i}, Y/X at {base+i*0x230+0x228:08X} '
                          f'= {y:08X}/{x:08X}')
        result.append(f'{label} scale test, {len(fields)} positive nonroot IDs, '
                      f'{matches} fit, {missing} unresolved')
        if not matches and not missing:
            result.append(f'{label} model excluded for a single unchanged child')
    return result


def rounded(value):
    out, = struct.unpack('<f', struct.pack('<f', value))
    if not math.isfinite(out) or 0 < abs(out) < 2**-126:
        raise ValueError('Nonstandard component')
    return out


def projection_frame(caller, captured):
    """Check the active December frame before interpreting former builder slots."""
    outer = caller + 0x2B4 + 4 + 0x10
    builder = ((outer - 16) & ~7) - 0x1F8

    def read(address, fmt):
        return struct.unpack('<'+fmt, captured(address, struct.calcsize('<'+fmt)))

    if (caller != 0x1AF850 or read(outer+0x48, 'I') != (0x50ABA9,)
            or read(outer+0x50, 'I') != (8,)  # completed all corners
            or read(outer-8, 'f') != read(outer+0x4C, 'f')
            or not 0 <= read(outer-8, 'f')[0] <= 1):
        raise ValueError('Unconfirmed corner pass')
    box = read(outer+0x18, '6f')
    if (box != read(outer+0x30, '6f') or any(low > high for low, high in zip(box, box[3:]))):
        raise ValueError('Inconsistent prepass bounds')
    for v in box:
        rounded(v)
    return builder, box, read


def axis_frame(caller, captured):
    """Validate the direction from the active frame and captured globals."""
    try:
        builder, box, read = projection_frame(caller, captured)
        direction = read(0x1AFBBC, '3f')
        if (direction != read(0x5FCE08, '3f') or direction[0] != 0
                or not 0.70 < direction[1] < 0.71 or not -0.71 < direction[2] < -0.70):
            return None
        return builder, box, read
    except (ValueError, OverflowError, struct.error):
        return None


def stack_x_axis(caller, captured):
    """Independent SSE X test for a pure X rotation, without the old view."""
    frame = axis_frame(caller, captured)
    if frame is None:
        return None
    builder, box, read = frame
    try:
        # 00511691 writes root.xyz - 256*direction to B+A0.
        # For X the translation matrix gets exactly -origin.
        origin = rounded(read(builder+0xA0, 'f')[0])
        low, high = (rounded(x-origin) for x in box[0::3])
        if (low >= high or read(builder+0x90, 'd') != (low,)
                or read(builder+0x78, 'd') != (high,)):
            return None
        scale = rounded(1 / rounded(high-low))
        if read(builder+0xB8, 'f') != (scale,):
            return None
        tx = rounded(rounded(-origin*scale) + rounded(-low*scale))
        return box[0], box[3], scale, tx
    except (ValueError, OverflowError, ZeroDivisionError, struct.error):
        return None


def receiver_axis(frame, sample):
    """Check a second X translation without reading the former origin."""
    from Docs.stability.clip_receiver import invert_receiver
    builder, box, read = frame
    try:
        low, = read(builder+0x90, 'd')
        high, = read(builder+0x78, 'd')
        if (box[0] >= box[3] or low >= high or rounded(low) != low or rounded(high) != high):
            return None
        scale = rounded(1 / rounded(high-low))
        if read(builder+0xB8, 'f') != (scale,):
            return None
        tx = invert_receiver(scale, *sample[2:])
        if tx is not None:
            return box[0], box[3], scale, tx
    except (ValueError, OverflowError, ZeroDivisionError, struct.error):
        return None


def stack_translation(caller, captured):
    """Check the full SSE view against both axes, including corner seven."""
    try:
        builder, box, read = projection_frame(caller, captured)
        if box[3:] != read(builder+0x84, '3f'):
            return None
        view = read(builder+0xF8, '16f')
        if view[3::4] != (0, 0, 0, 1):
            return None
        for v in view:
            rounded(v)
        # 005BB876..7C groups (x*a + y*b) and (z*c + t) separately.
        def component(mask, axis):
            x, y, z = (rounded(box[k + 3*((mask >> k) & 1)] * view[4*k+axis])
                       for k in range(3))
            return rounded(rounded(x+y) + rounded(z+view[12+axis]))

        result = []
        for axis in (0, 1):
            values = [component(mask, axis) for mask in range(8)]
            low, high = min(values), max(values)
            if low == high or read(builder+0x90+8*axis, 'd') != (low,):
                return None
            if axis == 0 and read(builder+0x78, 'd') != (high,):
                return None
            scale = rounded(1 / rounded(high-low))
            if read(builder+0xB8+20*axis, 'f') != (scale,):
                return None
            # Two separate matrix products. Do not fuse the translation.
            result.append(rounded(rounded(view[12+axis]*scale) + rounded(-low*scale)))
        return tuple(result)
    except (ValueError, OverflowError, ZeroDivisionError, struct.error):
        return None


def exception_math(context, captured, stack):
    """Check only the pinned exception context. No other thread or live reads."""
    if len(context) != 716:
        return ['Exception math context unavailable'], stack
    flags, = struct.unpack_from('<I', context)
    lines = [f'Exception ContextFlags {flags:08X}']
    if flags & 0x00FF0000 != 0x10000:
        return lines + ['Missing x86 context flags'], stack

    controls = set()
    for name, flag, pos in (('legacy', 8, 28), ('extended', 32, 204)):
        if not flags & flag:
            continue
        cw, = struct.unpack_from('<H', context, pos)
        pc = (cw >> 8) & 3
        # Reject zero/uninitialized images, reserved bits and undefined PC.
        if not cw & 0x40 or cw & 0xE080 or pc == 1:
            lines.append(f'{name} x87 word unavailable or inconsistent')
            continue
        controls.add(cw)
        precision = (24, None, 53, 64)[pc]
        lines.append(f'{name} x87 {cw:04X}, precision {precision}, rounding bits {(cw >> 10) & 3}')
    if not controls:
        lines.append('No usable exception x87 control word')
    elif len(controls) > 1 or any(cw & 0xF00 for cw in controls):
        lines.append('Review 24-bit nearest assumption before using conditional grid results')
    if not flags & 32:
        return lines + ['Extended state not flagged'], stack
    mxcsr, = struct.unpack_from('<I', context, 204+24)
    if not 0 < mxcsr <= 0xFFFF:
        return lines + ['Extended control state unavailable or inconsistent'], stack
    lines.append(f'MXCSR {mxcsr:04X}, rounding bits {(mxcsr >> 13) & 3}, FTZ {mxcsr >> 15}')

    # 005BB840 leaves a distinctive register pattern. XMM0 holds Z,W,Z,W
    # after MOVHLPS. XMM4..6 each contain a broadcast source component.
    regs = [struct.unpack_from('<4f', context, 204+160+16*i) for i in range(7)]
    out, y, zt, translation = regs[:4]
    if (not all(math.isfinite(x) for reg in regs for x in reg)
            or out[:2] != out[2:] or (out[3], y[3], zt[3], translation[3]) != (1, 0, 1, 1)
            or any(reg != (reg[0],)*4 for reg in regs[4:])):
        return lines + ['No matching SSE receiver residue'], stack
    candidate = translation[:2]
    lines.append(f'SSE residue pattern, candidate XMM3 XY {candidate}')
    try:
        source = struct.unpack('<3f', captured(0x7AE5C0, 12))
        result_z, = struct.unpack('<f', captured(0x7AE588, 4))
        method, = struct.unpack('<I', captured(0x79E0C4, 4))
    except (ValueError, struct.error):
        lines.append('SSE global cross-check unavailable')
    else:
        if (source == tuple(reg[0] for reg in regs[4:]) and result_z == out[0]
                and method == 0x5BB840):
            lines.append('SSE dispatch, source XYZ and result Z match exception registers')
            if stack is None:
                return lines, candidate
            if candidate != stack:
                return lines + ['Stack and corroborated XMM3 disagree, withholding grid checks'], None
        else:
            lines.append('SSE globals do not corroborate the register pattern')
    if stack == candidate:
        lines.append('Stack and XMM3 translation candidates agree')
    return lines, stack


def translation_checks(tx, ty, prior_matches, ordinal=607):
    """Necessary conditions only, specific to the six published words."""
    rows = []
    if -512 < ty < 513:
        if -128 < tx < 129:
            rows.append('positive X')
        if -256 < tx < 257:
            rows.append('negative X')
    yield f'Conditional translation Tx={tx:.9g}, Ty={ty:.9g}'
    yield '608 translation-only rows with positive Y: ' + (', '.join(rows) or 'none')
    if prior_matches and not (-1/128 < tx < 1/128 + 2**-24
                              and -1/64 < ty < 1/64 + 2**-23):
        label = 'Last nonempty polygon' if ordinal is None else str(ordinal)
        yield f'{label} and 608 require different scales or a failed projection assumption'
        if ordinal is None:
            yield ('If two visits with an ordinary emitting root, compare the rejected 607 '
                   'subset with distinct final root IDs')


def projection_evidence(caller, captured, context, index, points, previous):
    """Return a checked source X transform only when corroborating checks permit it."""
    from Docs.stability.clip_axis import SSE_METHODS, axis_report, box_report, dispatch_check
    from Docs.stability.clip_axis import separates_previous
    from Docs.stability.clip_receiver import receiver_sample
    from Docs.stability.clip_grid import joint_report
    matches, conflicts = dispatch_check(captured)
    print(f'Captured projection methods matching SSE setup {matches}/{len(SSE_METHODS)}')
    if conflicts:
        print('Other target at', ', '.join(f'{cell:08X}' for cell in conflicts))
        print('Withholding SSE projection checks. Missing cells alone are inconclusive.')
        lines, _ = exception_math(context, captured, None)
        for line in lines:
            print(line)
        return None
    stack = stack_translation(caller, captured)
    if stack is None:
        print('No consistent stack translation under the SSE corner model')
    else:
        print('Former matrix inputs match corner extrema and scales', stack)
    lines, translation = exception_math(context, captured, stack)
    for line in lines:
        print(line)
    axis = stack_x_axis(caller, captured)
    frame = axis_frame(caller, captured)
    bounds = frame[1][0::3] if frame is not None else None
    sample = receiver_sample(caller, captured) if frame else None
    if sample:
        print(f'Candidate receiver loop branch {sample[0]}, {sample[1]} entries')
        recovered = receiver_axis(frame, sample)
        if recovered is not None:
            print(f'Receiver X cancellation gives Tx={recovered[3]:.9g} if residue is current')
            if axis is not None and axis != recovered:
                print('Receiver and origin disagree, withholding grid checks')
                return None
            axis = recovered
        elif axis is not None:
            try:
                result = rounded(rounded(sample[2]*axis[2])+axis[3])
            except (ValueError, OverflowError):
                result = None
            if result != sample[3]:
                print('Receiver and origin disagree, withholding grid checks')
                return None
            print('Receiver X agrees with origin, no independent inverse')
    if ((stack is not None and translation is None)
            or (axis is not None and translation is not None and translation[0] != axis[3])):
        print('Projection evidence conflicts, withholding grid checks')
        return None
    fallback = bounds if axis is None and translation is None else None
    if axis is None:
        print('No independent X reconstruction from surviving operands')
    else:
        print(f'Conditional pure X rotation, reciprocal span {axis[2]:.9g}, Tx={axis[3]:.9g}')
    if translation is not None or axis is not None or fallback is not None:
        # The grid exclusions apply only to these exact incident values.
        if index != 608 or points != [(2141009408, 1099106944), (2134287104, 1081390848),
                                      (-2145246976, 1109699328)]:
            raise ValueError('Recheck projection bounds for changed points')
        ordinal, pairs = previous or (None, None)
        if bounds and pairs == DECEMBER_PREVIOUS and separates_previous(*bounds):
            label = 'Last nonempty polygon' if ordinal is None else str(ordinal)
            print(f'Active X endpoints {bounds} separate {label} from 608 without an origin '
                  'estimate, under both 24-bit and wide projection assumptions')
            if ordinal == 607:
                print('Under those assumptions 608 must start a visit. Check the archive boundary subset.')
            else:
                print('Ordinal unknown. With two visits compare rejected 607 and distinct final root IDs.')
        if axis is not None:
            for line in axis_report(axis):
                print(line)
        elif fallback is not None:
            prior_label = None
            if pairs == DECEMBER_PREVIOUS:
                prior_label = 'last nonempty polygon' if ordinal is None else '607'
            for line in box_report(*fallback, prior_label, receiver=sample):
                print(line)
        if translation is not None or axis is not None:
            for line in joint_report(*(translation if translation is not None else (axis[3],))):
                print(line)
        if translation is not None:
            for line in translation_checks(*translation, pairs == DECEMBER_PREVIOUS, ordinal):
                print(line)
        elif axis is not None:
            tx = axis[3]
            if not -256 < tx < 257:
                print('X alone excludes both scale signs for 608 under the 24-bit model')
            elif not -128 < tx < 129:
                print('X alone excludes positive scale for 608 under the 24-bit model')
            if pairs == DECEMBER_PREVIOUS and not -1/128 < tx < 1/128 + 2**-24:
                label = 'Last nonempty polygon' if ordinal is None else str(ordinal)
                print(f'{label} and 608 require different scales or a failed X assumption')
    return axis


def check_projection(loop_bp, index, points, regs, captured, ranges, image, base, context):
    """Correlate the surviving caller frame with this build's static producer."""
    def word(va):
        return struct.unpack('<I', captured(va, 4))[0]

    def static(fmt, va):
        return struct.unpack_from('<' + fmt, image, va-base)[0]

    # 529933 returns with RET 4. Its last saved register (EDI) still
    # holds the vertex allocation from 512A5D. The calling function
    # spilled EBX (index allocation) at its own ESP + 1C.
    caller = loop_bp + 12
    vertex_base = word(loop_bp-0x38)
    emitted, capacity, allocated, triangles, produced = struct.unpack(
        '<5I', captured(caller+0x10, 20))
    record = triangles + index*12
    if not (index < emitted <= allocated and produced == capacity):
        raise ValueError('Unexpected projection counts')
    print(f'Vertices {produced}/{capacity} at {vertex_base:08X}, '
          f'triangles {emitted}/{allocated} at {triangles:08X}, record {record:08X}')

    # 5128D0 reserves 2A4 bytes and pushes four registers. Its first
    # and fourth arguments survive above the return address.
    ret = caller + 0x2B4
    obj, matrix = word(ret+4), word(ret+16)
    renderer = word(loop_bp-0x34)
    # Cross-check ENGINE's outer hunt frame and static RTTI links.
    if renderer != word(0x1AFC98) or word(0x1AFBD0) != 0x41CC34:
        raise ValueError('Hunt frame mismatch')
    for table, name in ((0x5C4AE4, b'.?AVSD3D6Parser@@'),
                        (0x5C56A4, b'.?AVCTex2XAARen@@')):
        locator = static('I', table-4)
        descriptor = static('I', locator+12)
        if captured(descriptor+8, len(name)+1) != name + b'\0':
            raise ValueError('Unexpected renderer type')
    rects = [struct.unpack('<4i', captured(p, 16)) for p in (0x1AFC9C, 0x1AFC70)]
    print('SD3D6Parser rectangles', rects, 'texture renderer CTex2XAARen')
    if (word(ret) != 0x5131A0 or matrix != obj+0xDC
            or word(loop_bp-0x30) != 0x5C56A4
            or captured(0x1AFBBC, 12) != captured(0x5FCE08, 12)):
        raise ValueError('Unexpected projection frame')
    # Candidate vtables from the archive. Runtime receiver storage is absent.
    for table, methods in (
        (0x5C4AE4, {0x25C: 0x512E30, 0x268: 0x5115E0, 0x274: 0x5128D0,
                    0x288: 0x5124E0, 0x28C: 0x512570}),
        (0x5C56A4, {0x10: 0x529F50, 0x14: 0x529F60, 0x20: 0x529F10,
                    0x24: 0x529F30, 0x28: 0x529933}),
    ):
        if any(static('I', table+k) != v for k, v in methods.items()):
            raise ValueError('Candidate projection table mismatch')
    # Each producer invocation pushes six arguments, a return address,
    # 16 bytes of locals and four saved registers. These are stale words
    # in reused stack storage, not another active frame.
    residue = caller - 2*(6*4 + 4 + 16 + 4*4) - 4
    if (word(residue) != 0x5126C9 or word(residue+12) != caller+0x20
            or word(residue+16) != triangles):
        raise ValueError('Producer residue mismatch')
    print(f'Projection matrix {matrix:08X}, nested producer residue at {residue:08X}')

    for line in hunt_globals(renderer, word):
        print(line)
    for line in upper_history(word):
        print(line)
    prior, previous = prior_polygon(regs, loop_bp, index, word)
    for line in prior:
        print(line)
    axis = projection_evidence(caller, captured, context, index, points, previous)
    extra = shadow_slots(caller, obj, triangles, word)
    print('Additional shadow slot matches (conditional on frame and storage reuse)')
    for key, value in extra.items():
        print(f'{key}: {value:08X}' if key.endswith('base') else f'{key}: {value}')
    print('Missing or inconsistent groups omitted. Child position is not a record ID.')
    for line in child_scales(extra, renderer, word, x_axis=axis):
        print(line)

    for label, start, size in (
        ('vertex allocation', vertex_base, capacity*8),
        ('triangle allocation', triangles, allocated*12),
        ('triangle record', record, 12), ('matrix', matrix, 64),
        ('source pointer', renderer+0x47364, 4),
        ('clipper', regs['EAX'], 0x4054),
    ):
        if any(b < start+size and start < b+length for b, length, _ in ranges):
            raise ValueError(f'Recheck coverage for {label}')
        print(f'No captured bytes in {label} {start:08X}..{start+size-1:08X}')

    height, width = struct.unpack('<II', captured(caller+0x40, 8))
    scale = static('f', 0x5C1630)
    limit = max(static('d', 0x5C5258), static('f', 0x51262D))
    ceiling = limit * scale * (max(height, width) - static('d', 0x5C0EE0))
    conservative = math.ceil(ceiling)
    outside = sum(not 0 <= x <= conservative for pair in points for x in pair)
    print(f'Candidate {width}x{height} projection upper bound before conversion '
          f'~{ceiling:.3f}. Outside 0..{conservative}: {outside}/6')

    # 4F786D..7B initializes three surface classes. 528CF4, 528D00 and
    # 528DA8 reject entirely outside edges, then enter on upper equality.
    def upper_branch(a, b, bound):
        lo, hi = sorted((a, b))
        return lo <= bound and hi >= 0 and hi >= bound

    for size in struct.unpack('<3I', captured(0x5FCE24, 12)):
        bound = size*2 - 1
        coords = range(math.ceil((size-1)*scale*limit) + 1)
        hits = sum(upper_branch(a, b, bound) for a in coords for b in coords)
        observed = upper_branch(points[1][0], points[2][0], bound)
        print(f'Size {size}, upper branch at {bound}: {hits}/{len(coords)**2} '
              f'normal pairs, incident edge {observed}')


def conversion_evidence(dump, modules, captured):
    """Identify the conversion and allocation runtimes without opening any DLL."""
    def read(fmt, pos):
        return struct.unpack_from('<' + fmt, dump, pos)

    candidates = []
    for j in range(read('I', modules)[0]):
        entry = modules + 4 + j*108
        base, length, checksum, stamp, name = read('QIIII', entry)
        path = dump[name+4:name+4+read('I', name)[0]].decode('utf-16-le', errors='replace')
        name = path.rsplit('\\', 1)[-1].lower()
        if name not in ('msvcrt.dll', 'mfc42.dll'):
            continue
        sig, _, ms, ls = read('4I', entry+24)
        version = (f'{ms >> 16}.{ms & 65535}.{ls >> 16}.{ls & 65535}'
                   if sig == 0xFEEF04BD else 'unavailable')
        yield (f'{name[:-4].upper()}.dll version {version}, base {base:08X}, size {length:X}, '
               f'timestamp {stamp:08X}, checksum {checksum:08X}')
        if name == 'mfc42.dll':
            continue
        if (version, length, stamp, checksum) == ('7.0.26100.9711', 0xC7000, 0xACFF24F7, 0xD0390):
            try:
                mode, = struct.unpack('<I', captured(base+0xBEBA4, 4))
                handle, = struct.unpack('<I', captured(base+0xBDB68, 4))
                yield f'MSVCRT malloc selector {mode}, heap handle nonzero {bool(handle)} at fault only'
            except ValueError:
                yield 'Allocation state incomplete'
        candidates.append((base, length))
    if len(candidates) != 1:
        yield 'No unique MSVCRT.dll module, conversion target unresolved'
        return
    base, length = candidates[0]
    try:
        target, = struct.unpack('<I', captured(0x5C07E0, 4))
    except ValueError:
        yield '_ftol import cell unavailable, conversion width unknown'
        return
    if not base <= target < base + length:
        yield '_ftol import target outside recorded MSVCRT.dll, check dispatch before assuming conversion'
        return
    # Check only the contiguous prefix in this module. Coverage by itself
    # cannot establish a return width or identify a jump to another routine.
    covered = 0
    for offset in range(min(64, base+length-target)):
        try:
            captured(target+offset, 1)
        except ValueError:
            break
        covered += 1
    yield (f'_ftol target MSVCRT.dll RVA {target-base:08X}, '
           f'{covered}/64 leading bytes captured, conversion width unknown')


def analyze(lab=LAB, heap=None, last_point=False, selection=False, parent_fit=False, blend=None,
            pose=False, queue=False):
    parent_fit = parent_fit or blend is not None
    selection = selection or parent_fit or pose
    from Docs.stability.clip_dispatch import dispatch_copy, receiver_terms, scale_report
    from Docs.stability.clip_tail import compare_tail, corner_sources, predict, report, residues

    print('Verified')
    incident = lab / 'incidents' / INCIDENT.name
    dump = (incident / 'PrimalPrey.exe.160164.dmp').read_bytes()
    dump_hash = digest(dump)
    print('SHA256', dump_hash)
    if dump[:4] != b'MDMP' or dump_hash != DUMP_HASH:
        raise ValueError('Expected the preserved December minidump')

    def read(fmt, pos):
        return struct.unpack_from('<' + fmt, dump, pos)

    count, directory = read('II', 8)
    streams = {kind: start for kind, size, start in
               (read('III', directory + i * 12) for i in range(count))}
    ex = streams[6]
    thread, _, code, _, _, ip, nargs, _, access, address = read('IIIIQQIIQQ', ex)
    size, ctx = read('II', ex + 160)
    if code != 0xc0000005 or nargs < 2 or size != 716 or read('H', streams[7])[0] != 0:
        raise ValueError('Expected x86 access violation')
    print(f'Thread {thread:#x}, {code:#x}, access {access}, address {address:#010x}')
    names = 'EDI ESI EBX EDX ECX EAX EBP EIP CS EFLAGS ESP SS'.split()
    regs = dict(zip(names, read('12I', ctx + 156)))
    print(' '.join(f'{k}={v:08X}' for k, v in regs.items()))
    modules = streams[4]
    for j in range(read('I', modules)[0]):
        base, length, _, stamp, name = read('QIIII', modules + 4 + j * 108)
        if base <= ip < base + length:
            path = dump[name+4:name+4+read('I', name)[0]].decode('utf-16-le')
            print(f'{path.split(chr(92))[-1]} base {base:#010x}, offset {ip-base:#010x}, stamp {stamp:#x}')
            break
    else:
        raise ValueError('No containing image')
    memory = streams[5]
    ranges = [read('QII', memory + 4 + j * 16) for j in range(read('I', memory)[0])]

    def captured(va, length):
        for start, size, pos in ranges:
            if start <= va and va + length <= start + size:
                off = pos + va - start
                return dump[off:off+length]
        raise ValueError(f'Not captured at {va:08X}')

    instruction = captured(ip, 2)
    # This single known x86 instruction is decoded explicitly, with no debugger.
    if (instruction != bytes.fromhex('8B 12') or access or ip != regs['EIP']
            or address != regs['EDX'] or not path.lower().endswith('\\' + EXE.lower())):
        raise ValueError('Unexpected context')
    print('8B 12  MOV EDX, DWORD PTR [EDX]  (32-bit read)')
    if lab == LAB:
        ref = check()
        original = inventory(GAME)
        print('Files in verified archive', len(ref), 'Original identical', original == ref)
        if original != ref:
            raise ValueError('Use preserved baseline for diff')
    else:
        ref = json.loads((lab/'manifest.json').read_text())
    if not isinstance(ref, dict) or ref.get(EXE) != BUILD:
        raise ValueError('Manifest does not identify the December image')
    names = ('config.cfg', 'dgVoodoo.conf', 'trophies.txt')
    with zipfile.ZipFile(lab/'original.zip') as archive:
        listed = archive.namelist()
        if any(listed.count(name) != 1 for name in (EXE, *names)):
            raise ValueError('Missing or duplicate incident baseline member')
        baseline = {name: archive.read(name) for name in (EXE, *names)}
    for name, data in baseline.items():
        if digest(data) != ref[name]:
            raise ValueError(f'Archive mismatch for {name}')
    frame = check_frames(regs, captured, baseline[EXE], base)
    print('Primary exception stream and active frame checks')
    check_projection(*frame, regs, captured, ranges, baseline[EXE], base, dump[ctx:ctx+size])
    prediction = None
    copy = dispatch_copy(dump, streams.get(3), thread, dump[ctx:ctx+size], captured)
    if copy is not None:
        print('Stack exception copy 001AECAC matches fault thread, record and registers')
        lines, _ = exception_math(copy, captured, None)
        for line in lines:
            print('Stack copy:', line)
        active = axis_frame(0x1AF850, captured)
        terms = receiver_terms(copy, captured, active[1] if active else None)
        if terms is not None:
            print('Independent XMM1..6 check matches receiver XYZ. Candidate translation', terms[1])
            for line in scale_report(active[1], terms, dump, ranges):
                print(line)
            prediction = predict(copy, captured, active[1], terms)
            if prediction is not None:
                print('Empty-tag x87 slots 3..5 agree across layouts', residues(copy))
                triples = corner_sources(active[1], terms, prediction)
                for line in report(prediction, triples):
                    print(line)
            else:
                print('Last vertex register check inconclusive')
        else:
            print('No independent XMM1..6 receiver match')
    else:
        print('No corroborated stack copy of the exception context')
    if selection:
        from Docs.stability.clip_attachment import attachment_report
        from Docs.stability.clip_selection import root_diameter, selected_group, selection_report
        from Docs.stability.clip_stream import stream_report
        if prediction is None:
            raise ValueError('Selection comparison requires the final vertex reconstruction')
        with zipfile.ZipFile(lab/'original.zip') as archive:
            points, group = selected_group(archive, ref)
            diameter = root_diameter(archive, ref)
            attachment = attachment_report(archive, ref, captured)
        print('Conditional two-visit selection check, require the separate archive census')
        for line in selection_report(points, group, active[1], terms, prediction, triples):
            print(line)
        fits = [] if parent_fit else None
        for line in stream_report(captured, points, group, active[1], terms, prediction,
                                  triples, diameter, fits=fits):
            print(line)
        for line in attachment:
            print(line)
        if parent_fit or pose:
            previous = tuple(struct.iter_unpack('<ii', captured(regs['ESP']+0x54, 32)))
            if (previous != (*DECEMBER_PREVIOUS[1:], *DECEMBER_PREVIOUS[:2])
                    or any(captured(regs['ESP']+off, 4) != bytes(4) for off in (0x50, 0x98))):
                raise ValueError('Review older polygon and empty counters')
            with zipfile.ZipFile(lab/'original.zip') as archive:
                if pose:
                    from Docs.stability.clip_pose import pose_report
                    lines = pose_report(archive, ref, captured, copy, active[1],
                                        DECEMBER_PREVIOUS, prediction, dump, ranges)
                else:
                    from Docs.stability.clip_envelope import Envelope
                    from Docs.stability.clip_parent import parent_report
                    from Docs.stability.clip_stream import scratch
                    envelope = Envelope(scratch(captured), points, group, active[1], terms,
                                        prediction, triples)
                    lines = parent_report(archive, ref, active[1], fits, envelope, terms,
                                          DECEMBER_PREVIOUS, blend, captured)
                for line in lines:
                    print(line)
    for line in conversion_evidence(dump, modules, captured):
        print(line)
    if queue:
        from Docs.stability.clip_history import compare_queue, original_report
        for line in original_report(dump, ranges, captured, shadow_slots):
            print(line)
    heap_error = None
    if heap is not None:
        from Docs.stability.clip_heap import compare, matched_memory
        try:
            with heap.open('rb', buffering=0) as stream:
                memory = matched_memory(stream, captured, thread, dump[ctx+156:ctx+204])
                results = compare(memory, captured)
                if queue:
                    results.extend(compare_queue(memory, captured))
                if last_point:
                    results.append(compare_tail(memory, prediction, triples) if prediction is not None
                                   else 'Point 371 check requires corroborated register evidence')
            print('Additional dump matches the December exception, registers, code and frames')
            for line in results:
                print(line)
        except (OSError, ValueError) as exc:
            heap_error = exc
    for name in names:
        print(name, 'same as backup', (incident/name).read_bytes() == baseline[name])
    old = baseline['config.cfg'].decode('ascii').splitlines()
    new = (incident/'config.cfg').read_text(encoding='ascii').splitlines()
    print('\n'.join(difflib.unified_diff(old, new, 'original', 'incident', n=0, lineterm='')))

    print('Not verified')
    if heap_error is not None:
        print('Additional dump check incomplete', heap_error)
    print('The conversion import and module identity cannot establish overflow behavior.')
    print('Actual virtual dispatch, dimensions at production and cause of the extreme points.')
    if selection:
        print('The candidate owner, actual transform, per-axis error and uniformity are unknown.')
        print('The scratch may belong to another submission. Incoming matrices are fitted.')
    print('The archived dump alone cannot supply the face indices or point values.')
    print('Assumptions')
    if heap is not None:
        print('Additional evidence must belong to this same exception with unchanged storage.')
    print('Pinned build and December frame layout. Slot matches depend on unchanged values.')
    print('Display comparisons assume intact hunt locals and globals. No focus timeline is inferred.')
    print('Upper history requires zero-fill, positive limits, completed prior calls and no other writers.')
    print('Prior face requires consecutive calls, intact stack and no earlier upper copies.')
    print('Older polygon inference requires a nonempty X polygon earlier in this draw.')
    print('Last row check assumes the standard aligned 128-wide target and intact row tables.')
    print('Exception controls describe only the fault. SSE residue requires unchanged source,')
    print('matrix and checked lanes. The XMM1..6 check does not depend on XMM0.')
    print('Point 371 assumes intact empty-tag payloads, balanced x87 with initial TOP zero,')
    print('last vertex in the box, and unchanged storage and emitter scale shared with 608.')
    if selection:
        print('Selection requires the conditional archive candidate, stable group marks and one')
        print('affine map within each stated error. The uniform test also assumes a similarity.')
        print('The root bound needs only these two visits, both box extrema from the root,')
        print('one frame or convex interpolation, and the recorded local matrix on this child.')
    print('Grid checks assume intact evidence, SSE corner order, 24-bit nearest-even')
    print('arithmetic, 2x scale and wide truncation followed by low-dword storage.')
    print('Independent X assumes the recorded zero-X direction, finite nonzero cosine,')
    print('pure X rotation and matching SSE dispatch at projection. Missing cells cannot verify it.')
    print('Receiver X needs current loop saves and unchanged global input and output.')
    print('The independent inverse uses the two former extrema and reciprocal span.')
    print('X source tests also require the same marked vertices, box and source stream')
    print('at prepass and emission. Fitting ranges do not identify a live dimension.')
    print('The endpoint separation test needs both polygons inside the same source box,')
    print('normal binary32 inputs and nearest-even 24-bit or wider x87 arithmetic.')
    if queue:
        print('Slot comparison assumes stable status, one request and the specific fitted pose.')
    print('Queue results require unchanged records, current saves, valid local IDs,')
    print('finite traversal and stable nonnegative counts. A scale fit alone cannot identify a child.')
    print('Growth exclusions require intact scan locals, normal list resets and successful allocation.')
    print('The size prediction uses image tables. The stale child position cannot identify face 608.')
    return int(heap_error is not None)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lab', type=Path, default=LAB,
                        help='External Lab directory (checks only the four archive members used)')
    parser.add_argument('--heap', type=Path, help='Optional existing second dump of the exact same AV')
    parser.add_argument('--queue', action='store_true',
                        help='Check queue coverage and status address. With --heap compare fixed slots.')
    parser.add_argument('--last-point', action='store_true',
                        help='With --heap, also test four bytes at the final projected X')
    parser.add_argument('--selection', action='store_true',
                        help='Read the two candidate archive members to test the conditional geometry')
    poses = parser.add_mutually_exclusive_group()
    poses.add_argument('--pose', action='store_true',
                       help='Replay the fitted December pose with captured rotation tables')
    poses.add_argument('--parent-fit', action='store_true',
                       help='Include selection and check stored parent frames')
    poses.add_argument('--blend', type=float, metavar='FRACTION',
                       help='Include selection and sample adjacent and loop transitions at one fraction')
    args = parser.parse_args()
    if args.blend is not None and not 0 < args.blend < 1:
        parser.error('--blend requires a fraction between 0 and 1, exclusive')
    if args.last_point and args.heap is None:
        parser.error('--last-point requires --heap')
    try:
        status = analyze(args.lab, args.heap, args.last_point, args.selection,
                         args.parent_fit, args.blend, args.pose, args.queue)
    except (OSError, ValueError, KeyError, zipfile.BadZipFile, struct.error) as exc:
        print('Not verified')
        print('Incident check incomplete', exc)
        print('Assumptions')
        print('Interpret the findings only after all checks pass on the preserved December files.')
        status = 1
    raise SystemExit(status)
