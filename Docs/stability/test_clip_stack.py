"""Check the optional slot joins without a game installation or minidump."""
from itertools import product
from unittest import TestCase

from clip_replay import edge_path

from incident import (GROWTH_ALLOC, GROWTH_FIELD, child_scales, growth_exclusions,
                      hunt_globals, prior_polygon, shadow_slots)


class ShadowStackTests(TestCase):
    def setUp(self):
        # Invented register values at independently calculated December slots.
        self.words = {
            0x1AFB18: 8, 0x1AFB1C: 8*60, 0x1AFB20: 0x10002300,
            0x1AFB60: 0x50ABA9, 0x1AFB64: 0xDEADBEEF, 0x1AFB74: 8,
            0x1AFB88: 16, 0x1AFB98: 0x2300, 0x1AFB9C: 1, 0x1AFBC8: 0x50A2F6,
            0x1AF7D8: 3, 0x1AF7DC: 0x1AF860, 0x1AF7E0: 0x1AF870,
            0x1AF7E4: 0x20000000, 0x1AF7F0: 0xDEADBEEF, 0x1AF844: 0x10002300,
        }

    def read(self):
        def word(address):
            if address not in self.words:
                raise ValueError('not captured')
            return self.words[address]
        return shadow_slots(0x1AF850, 0x10002300, 0x20000000, word)

    def test_hunt_global_coverage_and_mismatch(self):
        words = {0x78EFD8: 41, 0x78EFD4: 73, 0x1AFC80: 73, 0x78F29C: 1, 0x78F2A0: 0}
        def read(address):
            if address not in words:
                raise ValueError('absent')
            return words[address]

        lines = list(hunt_globals(42, read))
        self.assertEqual(lines, ['Published parser vs hunt differs',
                                 'Published display vs hunt matches',
                                 'Display flag 0078F29C set', 'Display flag 0078F2A0 clear'])
        words.clear()
        self.assertTrue(all('unavailable' in line for line in hunt_globals(42, read)))
        words.update({0x78EFD8: 0, 0x78F238: 44, 0x78F240: 81, 0x1AFC80: 73})
        lines = list(hunt_globals(42, read))
        self.assertIn('includes null', lines[0])
        self.assertEqual(lines[2], 'Display setup packet vs hunt differs')

    def test_preceding_clip_writes_stop_before_saved_edi(self):
        # For a returning triangle with no upper copies, a rejected edge
        # appends nothing. An ascending lower clip appends two, others one.
        # Include the final closure copy even for an empty output polygon.
        counts = set()
        for xs in product((-2, -1, 0, 1, 2, 3, 4), repeat=3):
            pairs = list(zip(xs, xs[1:] + xs[:1]))
            paths = [edge_path(a, b, 3) for a, b in pairs]
            if any('upper' in path for path in paths):
                continue
            emitted = sum((path != 'reject') + (path == 'lower' and a < b)
                          for path, (a, b) in zip(paths, pairs))
            counts.add(emitted)
            self.assertLessEqual(0x1AF7A8 + 8*(emitted+1), 0x1AF7D8)
        self.assertEqual(max(counts), 5)

    def test_closure_and_nonempty_polygon_classes(self):
        # Two negatives, zero, two inside values, equality and above.
        # Equality and greater-than are distinct at both X boundaries.
        counts = set()
        for xs in product((-2, -1, 0, 1, 2, 3, 4), repeat=3):
            out = []
            for a, b in zip(xs, xs[1:]+xs[:1]):
                path = edge_path(a, b, 3)
                if 'upper' in path:
                    break
                if path == 'lower':
                    out.append(0)
                    if a < b:
                        out.append(b)
                elif path == 'inside':
                    out.append(b)
            else:
                count = len(out)
                counts.add(count)
                if count == 5:
                    self.assertEqual(out[0], 0)
                if count:
                    # Anything shorter would copy its first X into the
                    # second or third slot. Longer polygons include zero.
                    writes = out + out[:1]
                    if all(writes[:4]) and len(set(writes[:3])) == 3:
                        self.assertEqual(count, 3)
                        self.assertEqual(out, [xs[1], xs[2], xs[0]])
        self.assertEqual(counts, {0, 3, 4, 5})

    def test_matches(self):
        self.assertEqual(self.read(), {
            'root ordinal': 16, 'candidate record base': 0x10000000,
            'surface slot': 8, 'surface class': 1, 'candidate table size': 32,
            'candidate child list position': 3})

    def test_resolver_end_and_last_requester(self):
        self.words.update({0x1AFB8C: 0x1000237C, 0x1AFB90: 0x10002380, 0x1AFB94: 18*560})
        self.assertEqual(self.read()['candidate last requester'], 16)
        self.words[0x1AFB90] += 4
        self.assertNotIn('candidate last requester', self.read())
        self.assertEqual(self.read()['candidate queue count'], 18)
        for extent in (16*560, 18*560-1, 81*560):
            self.words[0x1AFB94] = extent
            self.assertNotIn('candidate queue count', self.read())

    def test_growth_slots_without_child_position(self):
        del self.words[0x1AF7D8]
        # No extent or requester required for a null allocation or off-grid field.
        for slot, value, key in ((0x1AFBA4, 0, GROWTH_ALLOC),
                                 (0x1AFBA8, 0x10002380, GROWTH_FIELD)):
            self.words[slot] = value
            checks = self.read()
            self.assertTrue(checks[key])
            self.assertIn('exactly two visits', ' '.join(child_scales(checks, 0, None)))
            del self.words[slot]
        # A non-null allocation and matching address might both be stale.
        self.words.update({0x1AFBA4: 42, 0x1AFBA8: 0x10002384})
        self.assertNotIn('two visits', ' '.join(child_scales(self.read(), 0, None)))
        self.words[0x1AFBA8] += 560
        self.assertNotIn(GROWTH_FIELD, self.read())
        self.words.update({0x1AFB8C: 0x1000237C, 0x1AFB90: 0x10002380})
        self.assertTrue(self.read()[GROWTH_FIELD])
        self.words[0x1AFB60] = 0
        self.assertNotIn(GROWTH_FIELD, self.read())

    def test_growth_conflict_and_upper_limit(self):
        self.words.update({0x1AFB94: 18*560, 0x1AFBA8: 0x10002384+560})
        self.assertNotIn(GROWTH_FIELD, self.read())
        self.words[0x1AFBA8] += 560
        self.assertTrue(self.read()[GROWTH_FIELD])
        report = child_scales(self.read(), 0, None)
        self.assertIn('conflicts with positive child position', report[0])
        self.assertNotIn('two visits', ' '.join(report))

    def test_growth_exclusions_against_list_updates(self):
        # Simulate each fresh list from empty, retaining the last two spills.
        # Try empty and stale locals before the first growth.
        base = 0x10000000
        for lengths in product((0, 1, 2, 5, 6), repeat=4):
            for field, allocation in ((0, 0), (base+0x84, 42)):
                for i, requests in enumerate(lengths):
                    capacity = 0
                    for j in range(requests):
                        if j == 0:
                            capacity = 1
                        else:
                            field = base + i*560 + 0x84
                            if j == capacity:
                                capacity += 4
                                allocation = 0x20000000 + i*128 + j*8
                for r, n in enumerate(lengths):
                    if not n:
                        continue
                    last = max(i for i, k in enumerate(lengths) if k)
                    for bound in (last-r, 3-r, 79):
                        if growth_exclusions(base+r*560, bound, field, allocation):
                            self.assertEqual(n, 1)

    def test_optional_dimension_coverage(self):
        checks = {'candidate record base': 0x10000000, 'candidate queue count': 2,
                  'candidate last requester': 0, 'root ordinal': 0, 'candidate child list position': 0}
        words = {}
        def report():
            def read(addr):
                if addr not in words:
                    raise ValueError('absent')
                return words[addr]
            return '\n'.join(child_scales(checks, 0xF680048, read))

        self.assertIn('exactly two visits', report())
        no_extent = {'candidate child list position': 0}
        self.assertIn('exactly two visits', child_scales(no_extent, 0, words.get)[0])
        no_extent['candidate child list position'] = 1
        self.assertNotIn('exactly two visits', child_scales(no_extent, 0, words.get)[0])
        self.assertNotIn('excluded', report())
        words[0x1000045C] = (-1091252544) % 2**32
        self.assertIn('0 fit, 1 unresolved', report())
        words[0x10000458] = 560454178
        self.assertIn('24-bit scale fit for ID 1', report())
        self.assertIn('Exact before X spill model excluded', report())
        del words[0x10000458]
        words[0x1000045C] = 64
        self.assertEqual(report().count('model excluded'), 2)
        words[0xF6C7378] = 3
        self.assertIn('Queue conflict', report())
        self.assertNotIn('excluded', report())

    def test_size_breaks(self):
        for slot, size_class in ((0, 0), (7, 0), (8, 1), (23, 1), (24, 2), (55, 2)):
            self.words[0x1AFB18] = self.words[0x1AFB74] = slot
            self.words[0x1AFB1C] = 60*slot
            self.words[0x1AFB9C] = size_class
            self.assertEqual(self.read()['surface class'], size_class)
        self.words[0x1AFB9C] = 0
        self.assertNotIn('candidate table size', self.read())

    def test_missing_and_reused_slots(self):
        del self.words[0x1AF7DC]
        self.words[0x1AFB98] += 1
        self.words[0x1AFB74] = 9
        self.assertEqual(self.read(), {})

    def test_reject_unmatched_outer_return_and_bad_position(self):
        self.words[0x1AFBC8] = 0
        self.words[0x1AF7D8] = 0x8000
        self.assertEqual(self.read(), {})


class ScratchHistoryTests(TestCase):
    def test_upper_residue(self):
        from incident import upper_history

        words = dict.fromkeys((0x792D60, 0x792D48, 0x792D90, 0x792D54, 0x792D7C, 0x792D84), 0)
        def read(address):
            if address not in words:
                raise ValueError('missing')
            return words[address]

        self.assertEqual(' '.join(upper_history(read)).count('excludes'), 2)
        words[0x792D90] = 127
        words[0x792D54], words[0x792D7C], words[0x792D84] = 0, 127, 63
        x, y, other = upper_history(read)
        self.assertIn('Prior upper X', x)
        self.assertIn('[63, 127]', y)
        self.assertIn('Outside', other)
        words[0x792D54] = 1  # now (1+127)/2 is 64, only equality survives
        self.assertIn('[127]', upper_history(read)[1])
        words[0x792D60] = 1
        del words[0x792D84]
        self.assertEqual(' '.join(upper_history(read)).count('missing'), 2)


def prior_frame():
    # Hypothetical counters and saves combined with the published scratch.
    r = 0x1159D310
    regs = {'ESP': 0x1AF754, 'EAX': r}
    words = {
        0x1AF754: 0, 0x1AF758: 0x1AF7A8, 0x1AF75C: r, 0x1AF760: 0x1AF828,
        0x1AF764: r, 0x1AF768: 0x528F0D, 0x1AF794: 608, 0x1AF798: r,
        0x1AF7A0: r, 0x1AF7A4: 3, 0x1AF7EC: 3, 0x1AF7FC: 0x1AF844, 0x1AF83C: 128,
    }
    for i, v in enumerate((25, 74, 34, 75, 26, 74, 25, 74)):
        words[0x1AF7A8+4*i] = v
    return regs, words


class PriorFaceTests(TestCase):
    def setUp(self):
        self.regs, self.words = prior_frame()

    def read(self):
        def word(va):
            if va not in self.words:
                raise ValueError('absent')
            return self.words[va]
        return '\n'.join(prior_polygon(self.regs, 0x1AF844, 608, word)[0])

    def test_rotation_and_rejection(self):
        self.assertIn('limits 127', self.read())
        self.assertIn('gather order (26, 74), (25, 74), (34, 75)', self.read())
        self.words[0x1AF7A4] = self.words[0x1AF7EC] = 0
        self.assertIn('607 candidate fully rejected', self.read())
        self.assertNotIn('gather order', self.read())

    def test_older_polygon_and_five_point_closure(self):
        self.words[0x1AF7A4] = self.words[0x1AF7EC] = 0
        self.assertIn('at or before 606', self.read())
        self.assertIn('start before 608', self.read())
        for self.words[0x1AF7D0] in (0, 1, 0xFFFFFFFF):
            self.assertEqual('excludes a polygon overwrite' in self.read(),
                             bool(self.words[0x1AF7D0]))
        self.words[0x1AF83C] = 32
        self.assertIn('conflicts with standard', self.read())
        self.assertNotIn('at or before 606', self.read())
        self.words[0x1AF83C] = 128
        for k in (1, 2, 4, 5):
            self.words[0x1AF7A4] = self.words[0x1AF7EC] = k
            self.assertIn('Count conflicts', self.read())
        self.words[0x1AF7A4] = self.words[0x1AF7EC] = 0
        self.words.update({0x1AF7E8: 128, 0x1AF7F0: 30, 0x1AF7F4: 35, 0x1AF7F8: 30})
        self.assertIn('Withholding', self.read())
        self.assertNotIn('at or before 606', self.read())

    def test_last_row_and_persistent_maximum(self):
        row = 0x12345000
        self.words.update({0x1AF7E8: row+128, 0x1AF7F0: row+30, 0x1AF7F4: 34, 0x1AF7F8: 30})
        self.assertIn('X 30..33', self.read())
        self.words[0x1AF7F4] = 35
        self.assertIn('Withholding', self.read())
        # A higher maximum from 0..606 survives. The final row has
        # sentinel endpoints and a wrapped start that is never followed.
        row = 0x90000000
        self.words.update({0x1AF7E8: row+128, 0x1AF7F0: 0x0FFFFFFF,
                           0x1AF7F4: 0x80000000, 0x1AF7F8: 0x7FFFFFFF})
        self.assertIn('earlier accepted row above 75', self.read())
        self.words[0x1AF7E8] -= 64
        self.assertIn('inferred stride 64', self.read())
        self.assertNotIn('gather order', self.read())
        del self.words[0x1AF7F0]
        self.assertIn('locals unavailable', self.read())
        self.assertIn('gather order', self.read())

    def test_avoid_attribution(self):
        for va in list(self.words):
            if va == 0x1AF83C:
                continue
            old = self.words.pop(va)
            self.assertNotIn('gather order', self.read())
            self.words[va] = old
        for va in (0x1AF754, 0x1AF758, 0x1AF7A4, 0x1AF7EC, 0x1AF7C0):
            self.words[va] += 1
            self.assertNotIn('gather order', self.read())
            self.words[va] -= 1
        self.words[0x1AF7B0] = 0
        self.assertNotIn('gather order', self.read())


class MatrixStackTests(TestCase):
    def setUp(self):
        import struct
        # Artificial axis permutation. World Y becomes negative view X.
        # The box maps to [4, 8] x [-6, 2], before normalization.
        self.data = {}
        def put(address, fmt, *args):
            self.data[address] = struct.pack('<'+fmt, *args)
        put(0x1AFB60, 'I', 0x50ABA9)
        put(0x1AFB68, 'I', 8)
        for address in (0x1AFB10, 0x1AFB64):
            put(address, 'f', 0.75)
        for address in (0x1AFB30, 0x1AFB48):
            put(address, '6f', -2, 2, 1, 6, 6, 3)
        put(0x1AF994, '3f', 6, 6, 3)
        put(0x1AFA08, '16f', 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 10, -4, 2, 1)
        put(0x1AF988, 'd', 8)
        put(0x1AF9A0, 'd', 4)
        put(0x1AF9A8, 'd', -6)
        put(0x1AF9C8, 'f', 0.25)
        put(0x1AF9DC, 'f', 0.125)

    def read(self):
        from incident import stack_translation

        def captured(address, length):
            if address not in self.data:
                raise ValueError('absent')
            self.assertEqual(length, len(self.data[address]))
            return self.data[address]
        return stack_translation(0x1AF850, captured)

    def test_matrix_from_operands_only(self):
        self.assertEqual(self.read(), (1.5, 0.25))
        for address in list(self.data):
            old = self.data.pop(address)
            self.assertIsNone(self.read())
            self.data[address] = b'\xff'*len(old)
            self.assertIsNone(self.read())
            self.data[address] = old

    def test_grid_thresholds(self):
        from incident import translation_checks

        def report(tx, ty, previous=False):
            return '\n'.join(translation_checks(tx, ty, previous))

        for tx, ty in ((-256, 0), (257, 0), (0, -512), (0, 513)):
            self.assertIn('none', report(tx, ty))
        for tx in (-128, 129):
            self.assertNotIn('positive X', report(tx, 0))
            self.assertIn('negative X', report(tx, 0))
        self.assertNotIn('607', report(0, 0, True))
        self.assertNotIn('607', report(1, 1))
        self.assertIn('607', report(1, 1, True))
        earlier = list(translation_checks(1, 1, True, None))
        self.assertIn('Last nonempty polygon and 608', earlier[-2])
        self.assertIn('distinct final root IDs', earlier[-1])


class ExceptionMathTests(TestCase):
    def setUp(self):
        import struct
        self.context = bytearray(716)
        struct.pack_into('<I', self.context, 0, 0x1002F)
        struct.pack_into('<H', self.context, 28, 0xAAAA)
        struct.pack_into('<H', self.context, 204, 0x007F)
        struct.pack_into('<I', self.context, 228, 0x9FC0)
        for i, values in enumerate([(3, 1, 3, 1), (4, 5, 6, 0), (7, 8, 9, 1),
                                    (10, 11, 12, 1), (2,)*4, (3,)*4, (4,)*4]):
            struct.pack_into('<4f', self.context, 364+16*i, *values)
        self.data = {0x7AE5C0: struct.pack('<3f', 2, 3, 4),
                     0x7AE588: struct.pack('<f', 3),
                     0x79E0C4: struct.pack('<I', 0x5BB840)}

    def read(self, stack=None):
        from incident import exception_math
        def captured(address, size):
            if address not in self.data:
                raise ValueError('absent')
            return self.data[address]
        return exception_math(self.context, captured, stack)

    def test_secondary_control_copy_and_register_join(self):
        lines, pair = self.read()
        self.assertEqual(pair, (10, 11))
        self.assertIn('extended x87 007F, precision 24', '\n'.join(lines))
        self.assertIsNone(self.read((1, 2))[1])
        self.assertEqual(self.read(pair)[1], pair)
        del self.data[0x7AE588]
        self.assertIsNone(self.read()[1])
        self.assertEqual(self.read((1, 2))[1], (1, 2))

    def test_ignore_fill_and_unflagged_or_changed_state(self):
        for index in (0, 231, 364, 448):
            saved = self.context[index]
            self.context[index] ^= 32
            self.assertIsNone(self.read()[1])
            self.context[index] = saved
        self.context[204:] = bytes([0xAA])*512
        lines, pair = self.read()
        self.assertIsNone(pair)
        self.assertIn('No usable exception x87 control word', lines)


class ConversionTests(TestCase):
    def test_report_only_recorded_module_and_contiguous_prefix(self):
        import struct
        from incident import conversion_evidence

        dump = bytearray(180)
        struct.pack_into('<IQIIII', dump, 0, 1, 0x70000000, 0x20000, 0, 1, 112)
        struct.pack_into('<4I', dump, 28, 0xFEEF04BD, 0, 0x10002, 0x30004)
        name = r'C:\local\msvcrt.dll'.encode('utf-16-le')
        struct.pack_into('<I', dump, 112, len(name))
        dump[116:116+len(name)] = name
        data = {0x70000100: b'x', 0x70000102: b'x'}
        def read(address, size):
            if address not in data:
                raise ValueError('absent')
            self.assertEqual(len(data[address]), size)
            return data[address]

        def report():
            return ' '.join(conversion_evidence(dump, 0, read))

        self.assertIn('cell unavailable', report())
        data[0x5C07E0] = struct.pack('<I', 0x70020000)
        self.assertIn('outside recorded', report())
        data[0x5C07E0] = struct.pack('<I', 0x70000100)
        self.assertIn('1.2.3.4', report())
        self.assertIn('RVA 00000100, 1/64', report())


class IncidentCommandTests(TestCase):
    def test_missing_and_unrelated_dump_stop_before_archive(self):
        from pathlib import Path
        import subprocess
        import sys
        from tempfile import TemporaryDirectory
        import incident

        with TemporaryDirectory() as path:
            lab = Path(path)
            folder = lab/'incidents'/incident.INCIDENT.name
            folder.mkdir(parents=True)
            for payload in (None, b'MDMP'+bytes(128)):
                if payload:
                    (folder/'PrimalPrey.exe.160164.dmp').write_bytes(payload)
                run = subprocess.run([sys.executable, '-B', incident.__file__, '--lab', path],
                                     capture_output=True, text=True)
                self.assertEqual(run.returncode, 1)
                self.assertFalse(run.stderr)
                self.assertEqual([line for line in run.stdout.splitlines()
                                  if line in ('Verified', 'Not verified', 'Assumptions')],
                                 ['Verified', 'Not verified', 'Assumptions'])
                self.assertIn('Incident check incomplete', run.stdout)
                self.assertNotIn('exactly two visits', run.stdout)
                if payload:
                    self.assertIn('Expected the preserved December minidump', run.stdout)


class AxisStackTests(TestCase):
    def setUp(self):
        import struct
        self.data = {}
        def put(address, fmt, *args):
            self.data[address] = struct.pack('<'+fmt, *args)

        put(0x1AFB60, 'I', 0x50ABA9)
        put(0x1AFB68, 'I', 8)
        for address in (0x1AFB10, 0x1AFB64):
            put(address, 'f', 0.75)
        for address in (0x1AFB30, 0x1AFB48):
            put(address, '6f', -400, 2, 1, -398, 6, 3)
        for address in (0x1AFBBC, 0x5FCE08):
            put(address, '3f', 0, 0.707107, -0.707107)
        put(0x1AF9B0, 'f', -399)
        put(0x1AF988, 'd', 1)
        put(0x1AF9A0, 'd', -1)
        put(0x1AF9C8, 'f', 0.5)

    def read(self):
        from incident import stack_x_axis

        def captured(address, size):
            if address not in self.data:
                raise ValueError('absent')
            self.assertEqual(len(self.data[address]), size)
            return self.data[address]
        return stack_x_axis(0x1AF850, captured)

    def test_recover_without_view_or_y_extrema(self):
        self.assertEqual(self.read(), (-400, -398, 0.5, 200))
        for address in list(self.data):
            old = self.data.pop(address)
            self.assertIsNone(self.read())
            self.data[address] = b'\xff'*len(old)
            self.assertIsNone(self.read())
            self.data[address] = old

    def test_reject_changed_direction_and_extrema(self):
        import struct
        self.data[0x1AF988] = struct.pack('<d', 1.000001)
        self.assertIsNone(self.read())
        self.data[0x1AF988] = struct.pack('<d', 1)
        for address in (0x1AFBBC, 0x5FCE08):
            self.data[address] = struct.pack('<3f', 1e-6, 0.707107, -0.707107)
        self.assertIsNone(self.read())

    def report(self):
        from io import StringIO
        from contextlib import redirect_stdout
        from clip_replay import POINTS
        from incident import DECEMBER_PREVIOUS, projection_evidence

        def captured(address, size):
            if address not in self.data:
                raise ValueError('absent')
            self.assertEqual(len(self.data[address]), size)
            return self.data[address]

        output = StringIO()
        with redirect_stdout(output):
            axis = projection_evidence(0x1AF850, captured, b'', 608, list(POINTS),
                                       (607, DECEMBER_PREVIOUS))
        return axis, output.getvalue()

    def test_missing_dispatch_vs_changed_method(self):
        import struct
        from clip_axis import SSE_METHODS

        axis, lines = self.report()
        self.assertIsNotNone(axis)
        self.assertIn('0/12', lines)
        for cell, method in SSE_METHODS.items():
            self.data[cell] = struct.pack('<I', method)
        axis, lines = self.report()
        self.assertIn('12/12', lines)
        self.assertIn('1 after binary32 box test', lines)
        self.assertIn('607 and 608 require different scales', lines)
        for cell in SSE_METHODS:
            saved = self.data[cell]
            self.data[cell] = bytes(4)
            axis, lines = self.report()
            self.assertIsNone(axis)
            self.assertIn(f'{cell:08X}', lines)
            self.assertIn('Withholding SSE projection', lines)
            self.assertNotIn('grid', lines)
            self.assertNotIn('Active-box', lines)
            self.data[cell] = saved

    def test_active_box_survives_loss_of_all_builder_locals(self):
        for address in [0x1AF9B0, 0x1AF988, 0x1AF9A0, 0x1AF9C8]:
            del self.data[address]
        axis, lines = self.report()
        self.assertIsNone(axis)
        self.assertIn('Active-box X retains 1 rounded', lines)
        self.assertIn('607 and 608 cannot share', lines)
        del self.data[0x1AFBBC]
        self.assertNotIn('Active-box', self.report()[1])

    def test_conflicting_full_view_suppresses_both_routes(self):
        from unittest.mock import patch
        with patch('incident.stack_translation', return_value=(201, 0)):
            axis, lines = self.report()
            self.assertIsNone(axis)
            self.assertIn('withholding grid checks', lines)
            self.assertNotIn('Active-box', lines)
            self.assertNotIn('child +22C', lines)

    def test_private_image_with_synthetic_frame_through_projection(self):
        """Join both halves of the incident reader without copying the EXE or a dump."""
        import struct
        from contextlib import redirect_stdout
        from io import StringIO
        from clip_axis import SSE_METHODS
        from clip_image import BASE, DEFAULT, read_build
        from clip_replay import POINTS, lower_scratch
        from incident import check_frames, check_projection

        if not DEFAULT.is_file():
            self.skipTest('Private December image absent')
        image = read_build(DEFAULT)
        stack = bytearray(0x600)
        start = 0x1AF700
        regs, slots = prior_frame()
        regs.update(EIP=0x528DCA, ECX=0x1AF78C, EDX=608)
        slots.update({
            0x1AF76C: 1, 0x1AF788: 0x529473, 0x1AF78C: 0x1AF820, 0x1AF790: 0x792D68,
            0x1AF7D4: 0x5126C9, 0x1AF7D8: 0, 0x1AF7DC: 0x1AF860, 0x1AF7E0: 0x1AF870,
            0x1AF7E4: 0xEB75020, 0x1AF7E8: 128, 0x1AF7F0: 30, 0x1AF7F4: 34, 0x1AF7F8: 30,
            0x1AF800: 0x529A65, 0x1AF804: 0x1AF818, 0x1AF80C: 0xEC59348,
            0x1AF810: 0xF680048, 0x1AF814: 0x5C56A4, 0x1AF840: 608*12,
            0x1AF844: 0xE8B78D4, 0x1AF848: 0x512AEC, 0x1AFB04: 0x5131A0,
            0x1AFB08: 0xE8B78D4, 0x1AFB14: 0xE8B79B0, 0x1AFB20: 0xE8B78D4,
            0x1AFB94: 1120, 0x1AFBC8: 0x50A2F6, 0x1AFBD0: 0x41CC34, 0x1AFC98: 0xF680048,
        })
        for addr, value in slots.items():
            struct.pack_into('<I', stack, addr-start, value)
        for addr, data in self.data.items():
            if start <= addr < start+len(stack):
                stack[addr-start:addr-start+len(data)] = data
        for i, pair in enumerate(POINTS + POINTS[:1]):
            struct.pack_into('<ii', stack, 0x1AF818-start+8*i, *pair)
        struct.pack_into('<5I', stack, 0x1AF860-start, 628, 372, 632, 0xEB75020, 372)
        struct.pack_into('<II', stack, 0x1AF890-start, 64, 64)
        for addr, pair in lower_scratch(POINTS[2], POINTS[1])[1].items():
            self.data[addr] = struct.pack('<ii', *pair)
        for addr, method in SSE_METHODS.items():
            self.data[addr] = struct.pack('<I', method)

        def captured(addr, size):
            if start <= addr <= start+len(stack)-size:
                return bytes(stack[addr-start:addr-start+size])
            if addr in self.data:
                self.assertEqual(len(self.data[addr]), size)
                return self.data[addr]
            if BASE <= addr <= BASE+len(image)-size:
                return image[addr-BASE:addr-BASE+size]
            raise ValueError('absent')

        def report():
            output = StringIO()
            with redirect_stdout(output):
                frame = check_frames(regs, captured, image, BASE)
                check_projection(*frame, regs, captured, [], image, BASE, bytes(716))
            return output.getvalue()

        lines = report()
        self.assertIn('saved EDI = 608', lines)
        self.assertIn('12/12', lines)
        self.assertIn('607 and 608 require different scales', lines)
        self.assertIn('exactly two visits', lines)
        self.assertIn('1 after binary32 box test', lines)
        struct.pack_into('<f', stack, 0x1AF9B0-start, 0)
        for addr in (0x1AF7A4, 0x1AF7EC):
            struct.pack_into('<I', stack, addr-start, 0)
        lines = report()
        self.assertIn('last nonempty polygon and 608 cannot share', lines)
        self.assertIn('Active-box X retains 1 rounded', lines)
        self.data[0x79E070] = bytes(4)
        lines = report()
        self.assertIn('Withholding SSE', lines)
        self.assertNotIn('Active-box', lines)

    def test_split_even_when_origin_fallback_and_old_locals_fail(self):
        import struct
        del self.data[0x1AF9B0]
        for addr in (0x1AFB30, 0x1AFB48):
            self.data[addr] = struct.pack('<6f', -32, 2, 1, -1, 6, 3)
        axis, text = self.report()
        self.assertIsNone(axis)
        self.assertIn('608 must start a visit', text)
        self.assertIn('No active-box X bound', text)
        for addr in (0x1AFB30, 0x1AFB48):
            self.data[addr] = struct.pack('<6f', -33, 2, 1, -1, 6, 3)
        self.assertNotIn('608 must start a visit', self.report()[1])

    def test_receiver_reconstruction_and_conflicts(self):
        import struct
        from test_clip_receiver import sample_data
        self.data.update(sample_data())
        self.assertIn('Receiver X cancellation gives Tx=200', self.report()[1])
        self.data[0x7AE580] = struct.pack('<f', 0.75)
        axis, text = self.report()
        self.assertIsNone(axis)
        self.assertIn('Receiver and origin disagree', text)
        self.assertNotIn('child +22C', text)
        self.data[0x7AE580] = struct.pack('<f', 0.5)
        del self.data[0x1AF9B0]
        self.assertEqual(self.report()[0], (-400, -398, 0.5, 200))
        del self.data[0x1AF988]
        axis, text = self.report()
        self.assertIsNone(axis)
        self.assertIn('Under both assumptions Tx=200', text)
        self.assertIn('1 after binary32 box test', text)
        self.data[0x7AE580] = struct.pack('<f', 0.75)
        self.assertIn('withholding fallback', self.report()[1])
        del self.data[0x1AFB00]
        self.assertNotIn('Receiver X', self.report()[1])
