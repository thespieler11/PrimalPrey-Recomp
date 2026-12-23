from itertools import product
from unittest import TestCase, main
from unittest.mock import patch

from profiles import IDS, digest
from shadow_quality import options, q2, resolve, work


CFG = (b'set gfx_shadowstatics "0" \r\nset gfx_shadowactors "1" \r\n'
       b'set gfx_shadowtree "0" \r\nset gfx_shadowquality "1" \r\nset gfx_landpop "18" \r\n')
TIERS = ((8, 64), (16, 32), (32, 16))


class QualityTests(TestCase):
    def test_held_delta_preserves_wrapper_and_all_other_bytes(self):
        self.assertNotIn("Q2", IDS)
        expected = CFG.replace(b'quality "1"', b'quality "2"')
        baseline = {"config.cfg": CFG, "dgVoodoo.conf": b"unchanged"}
        with patch("shadow_quality.render", return_value=baseline) as render, \
                patch("shadow_quality.Q2_HASH", digest(expected)):
            result = q2({})
            render.assert_called_once_with("G1", {})
        self.assertEqual(result, {"config.cfg": expected, "dgVoodoo.conf": b"unchanged"})
        self.assertEqual(baseline["config.cfg"], CFG)

    def test_unknown_setting_or_profile_is_rejected_before_render(self):
        for candidate in ("[Q2]\ngame.gfx_shadowquality = 0",
                          "[Q2]\ngame.gfx_shadowquality = 2\nDirectX.Filtering = 8",
                          "[G1]\ngame.gfx_shadowquality = 2"):
            with patch("pathlib.Path.read_text", return_value=candidate), \
                    patch("shadow_quality.render") as render, self.assertRaises(ValueError):
                q2({})
            render.assert_not_called()

    def test_drift_fails_closed(self):
        for cfg in (CFG, CFG.replace(b'actors "1"', b'actors "0"'),
                    CFG.replace(b'quality "1"', b'quality "2"')):
            with patch("shadow_quality.render", return_value={"config.cfg": cfg}), \
                    self.assertRaises(ValueError):
                q2({})
        with self.assertRaises(ValueError):
            q2({"config.cfg": b"drift"})

    def test_reject_ambiguous_or_unreviewed_inputs(self):
        self.assertEqual(options(CFG)["gfx_landpop"], 18)
        for bad in (CFG+CFG, CFG+b'set GFX_SHADOWQUALITY "2"',
                    CFG.replace(b'actors "1"', b'actors "2"'),
                    CFG.replace(b'quality "1"', b'quality "3"'),
                    CFG.replace(b'"18"', b'"256"'), CFG.replace(b'"18"', b'18'),
                    CFG.replace(b'gfx_shadowtree', b'missing')):
            with self.assertRaises(ValueError):
                options(bad)

    def test_clear_cost_and_dimension_guard(self):
        self.assertEqual(work(TIERS, 1), 229376)
        self.assertEqual(work(iter(TIERS), 2), 917504)
        for tiers, quality in ((TIERS, 0), (TIERS, True), (TIERS, 3), (((1, 65),), 1),
                               (((0, 64),), 1), (((1, 0),), 2), ((), 2)):
            with self.assertRaises(ValueError):
                work(tiers, quality)

    def test_binary_coverage_and_weight(self):
        for size, levels in ((4, 5), (16, 16)):
            codes = [resolve([255]*i+[0]*(size-i), 255) for i in range(size+1)]
            self.assertEqual(len(set(codes)), levels)
            self.assertEqual(codes, sorted(codes, reverse=True))
            self.assertEqual((codes[0], codes[-1]), (0xf000, 0))
            self.assertEqual(resolve([255]*size, 0), 0xf000)
            self.assertEqual(resolve([255]*size, 128), 0x8000)

    def test_replicating_samples_preserves_lookup(self):
        for block in product((0, 255), repeat=4):
            for weight in range(256):
                self.assertEqual(resolve(block, weight), resolve(block*4, weight))

    def test_reject_nonbyte_values_and_unknown_blocks(self):
        for samples, weight in (([0]*8, 255), ([False]*4, 1), ([0]*4, -1),
                                ([256]*16, 255), ([0]*4, 256)):
            with self.assertRaises(ValueError):
                resolve(samples, weight)


if __name__ == "__main__":
    main()
