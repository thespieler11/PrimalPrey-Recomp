"""Read-only check of the terrain detail path and its two independent config gates."""
import argparse
from dataclasses import dataclass
from pathlib import Path
import re
from struct import unpack_from

from hunt_view import verify_image
from profiles import IDS, INPUTS, render
from projection import BASE
from shadow_quality import q2


def audit(data):
    """Check the captured build's parser, texture load, binding and UV instructions."""
    def check(site, value):
        if data[site-BASE:site-BASE+len(value)] != value:
            raise ValueError(f"unexpected detail operand at {site:X}")

    def dword(site):
        return unpack_from("<I", data, site-BASE)[0]

    for pointer, key in ((0x600020, "gfx_texdetail"), (0x600058, "gfx_terrainblending")):
        check(dword(pointer), key.encode("ascii")+b"\0")
    for push, name in (
            (0x4f1706, "TXT-DetailID"), (0x52c787, "TXT-TSIndex"),
            (0x530237, "TXT-RepeatU"), (0x530266, "TXT-RepeatV"),
            (0x530145, "Linear"), (0x53015e, "TXT-TSMIPFilt"), (0x5301ac, "linear"),
            (0x5301cb, "none"), (0x5301e6, "point"),
            (0x52f33a, "TXT-TSColorOp"), (0x52f388, "modulate"),
            (0x52f3c8, "modulate2x"), (0x52f6a9, "texture"), (0x52f839, "current"),
            (0x52f8fd, "TXT-TSAlphaOp"), (0x52f969, "selectarg1"), (0x52fdaf, "diffuse")):
        check(push, b"\x68")
        check(dword(push+1), name.encode("ascii")+b"\0")
    for site, raw in (
            (0x524727, "8b 0d 20 00 60 00 8b 16 8d 46 44"),
            (0x525054, "8b 15 20 00 60 00 8b 06 8d 4e 44"),
            (0x525a85, "8b 4e 44 8b 15 20 00 60 00"),
            (0x525fdb, "8b 51 44 89 50 5c"), (0x4dc3e6, "8b 47 5c 89 86 70 42 00 00"),
            (0x5252e0, "8b 0d 58 00 60 00 33 c0 8a 86 b4 00 00 00"),
            (0x52601b, "8a 91 b4 00 00 00 89 90 8c 00 00 00"),
            (0x4dc44e, "8b 8f 8c 00 00 00 89 8e a0 42 00 00"),
            (0x4fb767, "8b 86 a0 42 00 00 85 c0 0f 84 d4 07 00 00"),
            (0x4f3eb9, "33 ff"), (0x4f3f1e, "8a 85 58 45 00 00"),
            (0x4f3f27, "a8 10 75 06 89 bd 70 42 00 00 b8 02 00 00 00"),
            (0x4f3f36, "66 39 85 5c 45 00 00 73 06 89 bd 70 42 00 00"),
            (0x4f3f45, "66 39 85 5e 45 00 00 73 06 89 bd 70 42 00 00"),
            (0x4f1722, "8b 8b 70 42 00 00 85 c9 74 6c"),
            (0x4f175f, "ff 92 cc 00 00 00 66 85 c0 7c 16"),
            (0x4f1778, "89 8f 24 05 00 00"), (0x52c79c, "89 85 d0 04 00 00"),
            (0x52f3d7, "c7 85 d4 04 00 00 05 00 00 00"),
            (0x52f6c5, "c7 85 d8 04 00 00 02 00 00 00"),
            (0x52f855, "89 9d dc 04 00 00"), (0x52f978, "c7 85 e0 04 00 00 02 00 00 00"),
            (0x52fdc6, "33 ff"), (0x52fdd1, "89 bd e4 04 00 00"),
            (0x5301bb, "c7 85 f8 04 00 00 03 00 00 00"),
            (0x5301ff, "8b 46 64 8b 8d f8 04 00 00 3b c1 73 06 89 85 f8 04 00 00"),
            (0x4facc6, "8b 97 f8 04 00 00 8b 40 38 52 6a 12 53 8b 08 50 ff 91 94 00 00 00"),
            (0x530254, "d9 9d 04 05 00 00"), (0x530277, "d9 9d 08 05 00 00"),
            (0x4fa77d, "8b 87 d0 04 00 00 3b c5"), (0x4fab02, "ff 91 94 00 00 00"),
            (0x4fad5a, "53 6a 0b 8b 40 38 53"),
            (0x4fad6a, "8b 97 04 05 00 00 89 94 9e 80 49 00 00"),
            (0x4fad77, "8b 87 08 05 00 00 89 84 9e 90 49 00 00"),
            (0x4fad98, "ff 92 8c 00 00 00"), (0x4fadb8, "8b 87 24 05 00 00"),
            (0x4fadcc, "8b 90 d0 04 00 00 41 3b d1"), (0x4faddf, "0f 85 96 f9 ff ff"),
            (0x4fb05e, "c6 44 81 04 37"), (0x4fb840, "c6 44 81 04 37"),
            (0x4dbca3, "c6 86 f8 72 04 00 80"),
            (0x4dc670, "8b 8e f4 72 04 00 8b 96 6c 72 04 00 6a 01 51 52"),
            (0x4dc68c, "e8 bf fa ff ff"), (0x4dc2b7, "88 46 ff eb 04 c6 46 ff 00"),
            (0x4fef85, "8b 44 81 18 8b c8 25 ff ff ff 00 c1 e9 18 51"),
            (0x4fef94, "8b 8d f4 72 04 00 8a 14 d1 8b cd 52 50 e8 2a fa ff ff"),
            (0x4fe9d7, "8a 81 f8 72 04 00"), (0x4fe9ed, "0f af c2 c1 f8 08 2a c8"),
            (0x4fea16, "0f af c2 0f af f2 81 e1 ff 00 00 00 25 ff 00 00 ff 0f af ca"),
            (0x4fea3f, "c1 e8 08 c1 e2 18 0b c2 c2 0c 00"),
            (0x4fede5, "e8 76 b9 ff ff"), (0x4fee02, "80 78 04 37"),
            (0x4fee1f, "f6 00 40 0f 84 07 01 00 00"), (0x4fefbb, "d8 8d 84 49 00 00 83 c1 2c"),
            (0x4fefd4, "d8 8d 94 49 00 00 d9 5c 01 fc"), (0x52ae28, "c7 44 24 1c 52 02 00 00")):
        check(site, bytes.fromhex(raw))


@dataclass(frozen=True)
class Settings:
    detail: bool
    blending: bool
    mips: bool

    def requested(self, layer):
        """Mode 2 primary and additional lists, before visibility and material checks."""
        return layer == 0 or self.blending

    def detail_gate(self, flags, first_limit, second_limit):
        """Parser +10 == 2. The +10 == 1 route reads a separate option."""
        return self.detail and bool(flags & 0x10) and first_limit >= 2 and second_limit >= 2


def settings(blob):
    def read(key):
        lines = [s for s in blob.splitlines() if s.startswith(b"set "+key+b" ")]
        if len(lines) != 1 or not (m := re.fullmatch(b'set '+key+br' "([01])" *', lines[0])):
            raise ValueError(f"expected one binary setting for {key.decode()}")
        return m[1] == b"1"
    return Settings(read(b"gfx_texdetail"), read(b"gfx_terrainblending"), read(b"gfx_landmipmapped"))


def configurations(image, incident):
    inputs = {name: (incident/name).read_bytes() for name in INPUTS}
    control = settings(inputs["config.cfg"])
    for name in IDS:
        if settings(render(name, inputs)["config.cfg"]) != control:
            raise ValueError(f"terrain setting drift at {name}")
    if settings(q2(inputs)["config.cfg"]) != control:
        raise ValueError("terrain setting drift at Q2")
    return settings((image.parent/"config.cfg").read_bytes()), control


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("incident", type=Path)
    args = parser.parse_args()
    audit(verify_image(args.image))
    installed, trial = configurations(args.image, args.incident)
    print("Installed", installed)
    print("Incident, G0-G5, Q2", trial)
