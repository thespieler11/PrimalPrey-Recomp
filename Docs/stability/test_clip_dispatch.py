"""In-memory fixtures. No private files or native code loading."""
from struct import pack, pack_into
from unittest import TestCase
from unittest.mock import patch

from Docs.stability import clip_dispatch as cd
from Docs.stability.clip_projection import f32
from clip_replay import december_copies, december_polygon
from clip_runtime import check


def exception_fixture():
    dump = bytearray(4096)
    start = 0x1AEC4C
    pack_into('<II', dump, 0, 1, 42)
    # End exactly one byte after ESP so truncating the range excludes ESP.
    pack_into('<QII', dump, 28, start, 0x1AF754-start+1, 256)
    pack_into('<4I', dump, 256, 0x1AEC5C, 0x1AECAC, 0x1AEC5C, 0x1AECAC)
    pack_into('<7I', dump, 272, 0xC0000005, 0, 0, 0x528DCA, 2, 0, 608)
    stream = bytearray(716)
    for pos, value in ((0, 0x1007F), (168, 608), (184, 0x528DCA), (196, 0x1AF754)):
        pack_into('<I', stream, pos, value)
    dump[352:1068] = stream
    pack_into('<I', dump, 352+28, 0x7F)

    def captured(address, size):
        p = address-start+256
        return bytes(dump[p:p+size])
    return dump, stream, captured


class DispatchTests(TestCase):
    def test_copy_requires_same_exception(self):
        dump, stream, read = exception_fixture()
        copy = cd.dispatch_copy(dump, 0, 42, stream, read)
        self.assertEqual(len(copy), 716)
        self.assertEqual(copy[28], 127)
        self.assertIsNone(cd.dispatch_copy(dump, 0, 43, stream, read))
        for pos in (28, 36, 40, 256, 264, 272, 284, 296, 352, 352+168, 352+196):
            bad = bytearray(dump)
            bad[pos] ^= 1
            self.assertIsNone(cd.dispatch_copy(bad, 0, 42, stream, read))
        for pos in range(140, 204, 4):
            stream[pos] ^= 1
            self.assertIsNone(cd.dispatch_copy(dump, 0, 42, stream, read))
            stream[pos] ^= 1

    def test_unique_product_and_rounding_plateau(self):
        self.assertEqual(cd.coefficient(4.0, 1.0, 0.0), 0.25)
        self.assertIsNone(cd.coefficient(4.0, 1025.0, 1024.0))
        self.assertIsNone(cd.coefficient(0.0, 1.0, 1.0))
        self.assertIsNone(cd.coefficient(1.0, -0.5, 0.0))

    @patch.object(cd, 'receiver_sample', return_value=(2, 2, 0, 0))
    @patch.object(cd, 'dispatch_check', return_value=(len(cd.SSE_METHODS), []))
    def test_receiver_requires_every_checked_term(self, dispatch, sample):
        # Construct XMM1..6 by the forward SSE products and addition order.
        # XMM0 is deliberately unrelated to the surviving terms.
        data = bytearray(716)
        src = (4179.9296875, 1657.359375, 4750.65576171875)
        tx = -41.46528625488281
        t = (tx, 39.27383041381836, -47.983436584472656, 1)
        box = (4069.783447265625, 0, 0, 4167.9326171875, 0, 0)
        sx = f32(1/(box[3]-box[0]))
        sy, sz = f32(0.012518760748207569), f32(0.0074702114798128605)
        y = (0, f32(src[1]*sy), f32(src[1]*sz), 0)
        zt = (tx, f32(t[1]-f32(src[2]*sy)), f32(t[2]+f32(src[2]*sz)), 1)
        result = f32(f32(src[0]*sx)+tx), f32(y[1]+zt[1]), f32(y[2]+zt[2])
        words = {0x7AE5C0: pack('<3f', *src), 0x7AE580: pack('<3f', *result)}
        for pos, v in ((28, 127), (204, 127), (228, 0x9FBB)):
            pack_into('<I', data, pos, v)
        for i, row in enumerate((y, zt, t, *((x,)*4 for x in src))):
            pack_into('<4f', data, 380+16*i, *row)

        def read(a, n):
            return words[a][:n]

        terms = cd.receiver_terms(data, read, box)
        self.assertEqual(terms, ((sx, sy, sz), t[:3]))
        self.assertIn('positive Y 108 before source check, common 0', next(cd.scale_report(box, terms)))
        for pos in (28, 204, 228, 384, 400, 416, 428, 444, 460):
            altered = data.copy()
            altered[pos] ^= 8
            self.assertIsNone(cd.receiver_terms(altered, read, box))
        words[0x7AE580] = pack('<3f', 0, 0, 0)
        self.assertIsNone(cd.receiver_terms(data, read, box))

    def test_wrong_runtime_rejected_before_parsing(self):
        with self.assertRaises(ValueError):
            check(b'unrecognized')

    def test_dimension_hits_use_virtual_alignment_signed_rounding_and_whole_words(self):
        data = b'begin' + pack('<iii', -1800000001, 610000002, 610000002)
        ranges = [(0x1001, 14, 2), (0x2001, 1, 16)]
        self.assertEqual(cd.dimension_hits(data, ranges, {-1800000000}, {610000000}),
                         (2, 1, 1))
        with self.assertRaises(ValueError):
            cd.dimension_hits(data[:-1], ranges, set(), set())

    def test_y_witness_is_a_forward_solution(self):
        box = (0, 1, 4, 2, 3, 8)
        point = cd.y_witness(box, 0.125, 0.5, 0.25)
        self.assertEqual(point, (2, 4))
        self.assertEqual(f32(f32(point[0]*0.125)-f32(point[1]*0.125)+0.5), 0.25)
        self.assertIsNone(cd.y_witness(box, 0.125, 0.5, 0.75))

    def test_both_upper_copies_across_all_december_limits(self):
        for limit in range(1, 128):
            for second in (False, True):
                self.assertEqual(december_copies(limit, (False, second)), ((2, 0x528DCA), ()))
            stop, partial = december_copies(limit, (True, False))
            self.assertEqual(stop, (3, 0x528DDF))
            self.assertEqual(len(partial), 1)
            self.assertEqual(partial[0][0], limit)
            polygon = december_polygon(limit, True)
            self.assertEqual(december_copies(limit, (True, True)), (None, (polygon[0], polygon[3])))
        self.assertEqual(december_copies(127, (True, False))[1], ((127, -1046475049),))
