from unittest import TestCase, main

from ground_detail import Settings, settings


SAMPLE = (b'set gfx_texdetail "1" \r\nset gfx_terrainblending "0" \r\n'
          b'set gfx_landmipmapped "1" \r\n')


class DetailSettingsTests(TestCase):
    def test_independent_options(self):
        self.assertEqual(settings(SAMPLE), Settings(True, False, True))
        for detail in (False, True):
            for blend in (False, True):
                config = Settings(detail, blend, True)
                self.assertTrue(config.requested(0))
                self.assertEqual(config.requested(2), blend)
                self.assertEqual(config.detail_gate(0x10, 2, 2), detail)

    def test_all_limits_required(self):
        opts = settings(SAMPLE)
        for missing in ((0xef, 2, 2), (0x10, 1, 2), (0x10, 2, 1)):
            self.assertFalse(opts.detail_gate(*missing))
        self.assertTrue(opts.detail_gate(0x90, 2, 8))

    def test_refuse_missing_duplicate_and_nonbinary(self):
        for bad in (SAMPLE.split(b"\n", 1)[1], SAMPLE*2, SAMPLE.replace(b'"0"', b'"2"')):
            with self.assertRaises(ValueError):
                settings(bad)


if __name__ == "__main__":
    main()
