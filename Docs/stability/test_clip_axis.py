"""Independent source enumeration for the December pure X rotation model."""
from ctypes import c_float
from struct import pack, unpack
from unittest import TestCase

from clip_axis import axis_report, coordinate, dimension_interval, ordered, source_witness, x_scales
from clip_projection import CLAMP, f32
from clip_replay import POINTS
from incident import child_scales


def brute(axis, signed_scale):
    """Enumerate every source float in a box entirely on one side of zero."""
    a, b, span, tx = axis
    first, last = (unpack('<I', pack('<f', n))[0] for n in (a, b))
    step = 1 if a > 0 else -1
    result = {}
    for bits in range(first, last+step, step):
        x, = unpack('<f', pack('<I', bits))
        u = c_float(c_float(x*span).value+tx).value
        value = int(c_float(max(0, min(u, CLAMP))*signed_scale*2).value)
        result.setdefault(value, x)
    try:
        return tuple(result[x % 2**32 - (2**32 if signed_scale < 0 else 0)] for x, _ in POINTS)
    except KeyError:
        return None


class AxisTests(TestCase):
    passing = (-400, -398, 0.5, 200)
    failing = (-4200, -4179, f32(1/21), 200)

    def test_same_translation_different_source_resolution(self):
        self.assertEqual(x_scales(self.passing), (16, 1, {-1303384832}))
        self.assertEqual(x_scales(self.failing), (16, 1, set()))
        self.assertIn('No common X dimension', ' '.join(axis_report(self.failing)))
        self.assertIn('-1303384895..-1303384767', ' '.join(axis_report(self.passing)))

    def test_direct_enumeration(self):
        for axis in (self.passing, self.failing, (200, 201, 1, -200)):
            self.assertEqual(brute(axis, -1303384832), source_witness(axis, -1303384832))
        axis = (300, 303, f32(1/3), -100)
        self.assertEqual(x_scales(axis), (17, 12, {-1303384832, 1416575232, 1835623040}))
        for scale in (1416560896, 1416575232, 1835623040):
            self.assertEqual(brute(axis, scale), source_witness(axis, scale))

    def test_zero_signs_and_fine_grid(self):
        values = [-1, -0.0, 0.0, 1]
        self.assertEqual(sorted(set(map(ordered, values))), list(map(ordered, values)))
        self.assertEqual([coordinate(ordered(x)) for x in values], values)
        axis = (-1, 1, 0.5, 0.5)
        self.assertIsNone(x_scales(axis))
        self.assertIn('finer', ' '.join(axis_report(axis)))
        self.assertIsNotNone(source_witness(axis, -1303384832))
        for tx in (-8, 9):
            # Just inside either bound, no exhaustive search is claimed.
            self.assertIsNone(x_scales((0, 1, 1, tx*0.999)))
        self.assertEqual(x_scales((256, 257, 1, -256)), (15, 0, set()))

    def test_raw_dimension_rounding_at_ties_and_signed_limits(self):
        for s in (-2**31, 2**31, -1303384832, 1416575232, 1835623040):
            lo, hi = dimension_interval(s)
            for d in range(s-150, s+150):
                self.assertEqual(lo <= d <= hi, -2**31 <= d < 2**31 and c_float(d-1).value == s)

    def test_joint_dimension_and_box_check(self):
        checks = {'candidate record base': 0x10000000, 'candidate queue count': 2,
                  'candidate last requester': 0, 'root ordinal': 0}
        words = {0x1000045C: (-1303384831) % 2**32, 0x10000458: 560454178}
        def read(va):
            if va not in words:
                raise ValueError('absent')
            return words[va]

        def report(axis):
            return ' '.join(child_scales(checks, 0xF680048, read, x_axis=axis))

        self.assertIn('24-bit scale fit', report(self.passing))
        self.assertIn('24-bit model excluded', report(self.failing))
        del words[0x1000045C]
        self.assertIn('0 fit, 1 unresolved', report(self.failing))
