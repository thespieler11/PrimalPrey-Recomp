"""Static, build-specific graphics landmarks and an offline Hor+ comparison."""
import argparse
from hashlib import sha256
from math import atan, degrees, isclose, radians, tan
from pathlib import Path
from struct import unpack_from
from uuid import UUID

BUILD = "4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278"
BASE = 0x400000
REF = 4/3
DUMP = "009a7c6281a3d1e26bb572e3e915c0ea35cb80addfb37e23556aedd981159858"


def landmarks(path):
    data = path.read_bytes()
    if sha256(data).hexdigest() != BUILD:
        raise ValueError("unexpected image, refusing build-specific interpretation")

    # All referenced sections have equal raw offsets and RVAs in this pinned PE.
    def fields(va, fmt):
        return unpack_from("<" + fmt, data, va - BASE)

    checks = {
        "Direct3D7 IID": (0x5ca348, "16s", (UUID("f5049e77-4861-11d2-a407-00a0c90629a8").bytes_le,)),
        "raster RTTI": (0x600ec8, "17s", (b".?AVSD3D6Raster@@",)),
        "raster vtable": (0x5c5734, "6I", (0x52a620, 0x52a640, 0x52a660, 0x52a8c0, 0x52a9d0, 0x52a8d0)),
        "half angle": (0x5c5660, "2d", (1/360, 3.14159265)),
        "setting": (0x5eee58, "4s7s", (b"55\0\0", b"cl_fov\0")),
        "comparison": (0x5c15a0, "f", (55.,)),
        "parser setters": (0x5c4b50, "I4xI", (0x4ddbf0, 0x4ddc70)),
        "parser getters": (0x5c4b6c, "I4xI", (0x4ddda0, 0x4dddf0)),
    }
    for name, (va, fmt, expected) in checks.items():
        if fields(va, fmt) != expected:
            raise ValueError(name)
    print(f"Matched {len(checks)} static landmarks in {BUILD}")


def saved_camera(path):
    return saved_parameters(path)[0]


def saved_parameters(path):
    """Only the known incident frame reconstructed by ENGINE, never a generic unwind."""
    data = path.read_bytes()
    if sha256(data).hexdigest() != DUMP:
        raise ValueError("unexpected incident dump")
    count, directory = unpack_from("<II", data, 8)
    streams = {kind: rva for kind, _, rva in
               (unpack_from("<III", data, directory + i*12) for i in range(count))}
    memory = streams[5]
    frame = 0x1afcb8
    for i in range(unpack_from("<I", data, memory)[0]):
        va, size, pos = unpack_from("<QII", data, memory + 4 + 16*i)
        if va <= frame - 0x84 and frame + 8 <= va + size:
            def local(offset, fmt="I"):
                return unpack_from("<" + fmt, data, pos + frame - va - offset)

            if (local(-4), local(8), local(0x20)) != ((0x560aa7,), (0x5a4841,), (0xf680048,)):
                raise ValueError("unexpected layout frame")
            rects = [local(k, "4i") for k in (0x1c, 0x48, 0x34)]
            values = [local(k, "f")[0] for k in (0x24, 0x78, 0x7c, 0x84)]
            print("Saved parser rectangles and layout rectangle", rects)
            print("Saved four parser parameters", values, "layout angle", local(0x54, "f")[0])
            return tuple(values)
    raise ValueError("layout frame unavailable")


def legacy(fov, aspect):
    if not (0 < fov < 180 and aspect >= REF):
        raise ValueError("expected a valid reference or wide perspective")
    return 1/tan(radians(fov/2)), 1/tan(radians(fov/(2*aspect)))


def candidate(reference, aspect):
    if aspect < REF:
        raise ValueError("narrower view needs a separate policy")
    x, y = reference
    return x * (REF / aspect), y


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--fov", type=float, default=55.)
    choice.add_argument("--dump", type=Path)
    args = parser.parse_args()
    landmarks(args.image)
    fov = saved_camera(args.dump) if args.dump else args.fov
    print("Model angle", fov, "degrees. Effective camera unverified.")
    print("viewport   old V     new H     new V      M11       M22")
    for w, h in [(640, 480), (1152, 864), (1920, 1200), (1920, 1080), (3440, 1440)]:
        aspect = w/h
        for angle in (30., 55., 72., 95., fov):
            ref = legacy(angle, REF)
            x, y = candidate(ref, aspect)
            # Center-relative horizontal screen displacement in units of output height.
            if y != ref[1] or not isclose(x * aspect, ref[0] * REF, rel_tol=1e-12):
                raise ValueError("center framing changed")
            if aspect == REF and (x, y) != ref:
                raise ValueError("4:3 identity failed")
        old_v = degrees(2 * atan(1/legacy(fov, aspect)[1]))
        new_h, new_v = (degrees(2 * atan(1/value)) for value in (x, y))
        print(f"{w:4}x{h:<4} {old_v:7.3f}   {new_h:7.3f}   {new_v:7.3f}   {x:8.5f}  {y:8.5f}")


if __name__ == "__main__":
    main()
