"""Small synthetic checks. No game folder, scratch files or launch required."""
from io import BytesIO
from struct import pack
import unittest
from unittest.mock import Mock, patch

import profiles
from stx_inventory import inspect


def layout(fmt="8888", color_shift=0, alpha_shift=0):
    # Synthetic 2x2 and 1x1 levels, one region, one tag, no authored pixels.
    header = pack("<4sI8xIII4xII4s", b"STEX", 1, 2, 2, 2, 1, 1, b"STEX")
    header += pack("<HcHc2xHH8x", 1, b"k", 1, b"v", 1, 0)
    header += pack("<H", len(fmt)) + fmt.encode("ascii") + pack("<II1104xH", 2, 2, 0)
    stride = 2 if fmt.startswith("5") else 3
    mask = len(fmt) == 4
    start = len(header) + 72
    for side in (2, 1):
        end = start + side * side * stride
        alpha = end if mask else 0xFFFFFFFF
        header += pack("<III16xII", side, side, side * stride, start + color_shift, alpha + alpha_shift)
        start = end + (side * side if mask else 0)
    return header + bytes(start - len(header))


def check(data):
    path = Mock()
    path.stat.return_value.st_size = len(data)
    path.open.return_value = BytesIO(data)
    result = inspect(path)
    path.open.assert_called_once_with("rb")
    return result


class TextureTests(unittest.TestCase):
    def test_layouts(self):
        for fmt in ("555", "5551", "888", "8888"):
            with self.subTest(fmt=fmt):
                self.assertEqual(check(layout(fmt)), (fmt, 2, 2, 2, 1))

    def test_bad_ranges(self):
        for data in (layout()[:-1], layout() + b"x", layout(color_shift=-1),
                     layout(alpha_shift=1), layout("555", alpha_shift=-1)):
            with self.assertRaises(ValueError):
                check(data)


class ProfileTests(unittest.TestCase):
    def test_reference_and_independent_quality_settings(self):
        self.assertEqual(profiles.settings("G0"), {})
        aspect = {"General.ScalingMode": "stretched_ar"}
        self.assertEqual(profiles.settings("G1"), aspect)
        for label, key, value in (("G3", "Resolution", "2x"), ("G4", "Antialiasing", "4x"),
                                  ("G5", "Filtering", "8")):
            self.assertEqual(profiles.settings(label), {**aspect, "DirectX." + key: value})

    def test_window_request(self):
        self.assertEqual(profiles.settings("G2"), {
            **profiles.settings("G1"),
            "game.gfx_fullscreen": "0",
            "General.FullScreenMode": "false",
            "DirectX.AppControlledScreenMode": "false",
            "General.CenterAppWindow": "true",
            "GeneralExt.WindowedAttributes": "borderless, fullscreensize",
        })

    def test_invalid_id_and_hashes(self):
        with self.assertRaises(ValueError):
            profiles.settings("G6")
        inputs = {name: b"" for name in profiles.INPUTS}
        with self.assertRaisesRegex(ValueError, "Input drift"):
            profiles.render("G0", inputs)
        pins = {name: profiles.digest(data) for name, data in inputs.items()}
        with patch.object(profiles, "INPUTS", pins), self.assertRaisesRegex(ValueError, "output hashes"):
            profiles.render("G0", inputs)


if __name__ == "__main__":
    unittest.main()
