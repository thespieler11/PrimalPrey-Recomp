"""Synthetic codec checks, including edited pixels and packed spare bits."""
from io import BytesIO
from struct import pack
import unittest
from PIL import Image
import stx


def fixture(fmt, colors, alpha=b""):
    header = pack("<4sI8xIII4xII4s", b"STEX", 1, 2, 1, 1, 0, 0, b"STEX")
    header += pack("<H", len(fmt)) + fmt.encode() + pack("<II1104xH", 2, 1, 0)
    pos = len(header) + 36
    return header + pack("<III16xII", 2, 1, len(colors), pos,
                         pos + len(colors) if alpha else 0xffffffff) + colors + alpha


class Codec(unittest.TestCase):
    def test_four_formats(self):
        for fmt in ("555", "5551", "888", "8888"):
            with self.subTest(fmt=fmt):
                color = pack("<HH", 0xfc00, 0x001f) if fmt[0] == "5" else bytes([0, 0, 255, 255, 0, 0])
                alpha = bytes([0, 1]) if len(fmt) == 4 else b""
                src = fixture(fmt, color, alpha)
                bundle = stx.unpack(src)
                self.assertEqual(bundle["header.bin"], src[:len(src)-len(color)-len(alpha)])
                with Image.open(BytesIO(bundle["mip-0.png"])) as image:
                    self.assertEqual(image.getpixel((0, 0)), (255, 0, 0) + tuple(alpha[:1]))
                    self.assertEqual(image.getpixel((1, 0)), (0, 0, 255) + tuple(alpha[1:]))
                self.assertEqual(stx.pack(bundle.__getitem__), src)

    def test_edit(self):
        bundle = stx.unpack(fixture("8888", bytes(6), b"\x00\xff"))
        image = Image.new("RGBA", (2, 1), (10, 20, 30, 100))
        png = BytesIO()
        image.save(png, "PNG")
        bundle["mip-0.png"] = png.getvalue()
        self.assertEqual(stx.pack(bundle.__getitem__), fixture("8888", bytes([30, 20, 10])*2, b"dd"))

    def test_reject_damage(self):
        src = fixture("555", bytes(4))
        for broken in (src[:-1], src[:31], src + b"\0"):
            with self.assertRaises(ValueError):
                stx.unpack(broken)
        bundle = stx.unpack(src)
        bundle["bit15-0.bin"] = b""
        with self.assertRaises(ValueError):
            stx.pack(bundle.__getitem__)
        png = BytesIO()
        Image.new("RGB", (4, 2)).save(png, "PNG")
        bundle["mip-0.png"] = png.getvalue()
        with self.assertRaisesRegex(ValueError, "dimensions"):
            stx.pack(bundle.__getitem__)


if __name__ == "__main__":
    unittest.main()
