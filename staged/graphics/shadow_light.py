"""Read-only weather-to-shadow diagnostic for the pinned build. No game code runs."""
import argparse
from dataclasses import dataclass
from math import asin, ceil, pi, sin
from pathlib import Path
from struct import unpack_from

from hunt_sampling import single
from hunt_view import verify_image
from projection import BASE
from shadow_quality import audit as check_quality, resolve

MONTHS = (31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)
ANGLE = single(3.14159)
MORNING = single(.006)
EVENING = single(.009)
FLOOR = single(.03)


def audit(data):
    """Check selected callers, constants, slot offsets and imports on this image."""
    check_quality(data)

    def expect(va, value, fmt="I"):
        if unpack_from("<"+fmt, data, va-BASE)[0] != value:
            raise ValueError(f"unexpected light operand at {va:X}")

    def code(va, raw):
        block = bytes.fromhex(raw)
        expect(va, block, f"{len(block)}s")

    for site, dest in ((0x473681, 0x4d549c), (0x4726cb, 0x4d5dc5),
                       (0x529a60, 0x529457), (0x529c81, 0x529595),
                       (0x4d565a, 0x4d7376), (0x4d5fd6, 0x4d6dbc),
                       (0x45d8c8, 0x41ac70), (0x45d90b, 0x579600), (0x579605, 0x5794b0),
                       (0x45d91f, 0x419f80), (0x45d92c, 0x45dbf0),
                       (0x45d99d, 0x59b2ec), (0x512add, 0x59b058),
                       (0x491ffb, 0x408db0),
                       *((p, 0x45d888) for p in (0x4d56c0, 0x4d573a, 0x4d57b1,
                                                   0x4d7036, 0x4d7103))):
        expect(site, 0xe8, "B")
        expect(site+1, dest-site-5, "i")
    for site in (0x4d54e8, 0x4d5fc5, 0x49200d):
        expect(site+2, 0x154)
    expect(0x5c4ae4+0x154, 0x513940)
    for slot, name in ((0x5c0870, b"sin"), (0x5c07e0, b"_ftol"), (0x5c07b0, b"rand")):
        rva = unpack_from("<I", data, slot-BASE)[0]
        expect(BASE+rva+2, name+b"\0", f"{len(name)+1}s")
    for va, value in ((0x45d8ee, ANGLE), (0x5c2010, MORNING), (0x5c200c, EVENING),
                      (0x5c2008, FLOOR), (0x45da4e, .25), (0x492023, 1.0)):
        expect(va, value, "f")
    for va, value in ((0x5c2018, -.2), (0x5c0ee0, 1.), (0x5c4590, 255.)):
        expect(va, value, "d")
    for va, raw in (
            (0x513940, "8d 81 54 02 00 00 c3"), (0x492020, "c7 40 10"),
            (0x4f58a7, "89 b5 64 02 00 00"), (0x50d3f7, "89 9d 64 02 00 00"),
            (0x4d7390, "ff 15 b0 07 5c 00"), (0x4d73a8, "83 7d fc 2a"),
            (0x4d73b2, "83 7d fc 54"), (0x4d7110, "05 dc 05 00 00"),
            (0x4d5faf, "3b 91 9c 00 00 00 76 24"),
            (0x579507, "8b 40 10 40"), (0x579535, "8b 40 0c"),
            (0x57960a, "b9 b4 00 00 00 2b c8 8b c1 99 8b c8 33 ca 2b ca"),
            (0x57961e, "b8 b4 00 00 00 2b c1 b9 e0 01 00 00 2b c8 89 0a 8d 84 41 1c 02 00 00"),
            (0x419f98, "8b 40 08"), (0x45dc08, "8b 40 04"),
            (0x45d926, "6b f6 3c"), (0x45d936, "39 75 a0 7d 08"),
            (0x45d966, "db 45 d4 d8 4d f0 da 75 a0 d9 5d 9c"),
            (0x59b2ec, "ff 25 70 08 5c 00"),
            (0x45d9a5, "d9 e0 dc 1d 18 20 5c 00 df e0 f6 c4 41 0f 85 90 00 00 00"),
            (0x45d9bb, "c7 41 10 00 00 80 3f"), (0x45d9c2, "83 7d d4 64 7d 20"),
            (0x45d9d6, "d8 0d 10 20 5c 00"), (0x45d9e5, "d9 59 10"),
            (0x45d9e8, "8b 55 a0 2b 55 d4 83 fa 64 7d 25"),
            (0x45da06, "d8 0d 0c 20 5c 00"), (0x45da15, "d9 58 10"),
            (0x45da43, "89 48 10"), (0x45da4b, "c7 42 10"),
            (0x512ac3, "d9 86 64 02 00 00 dc 2d e0 0e 5c 00"),
            (0x512ad7, "dc 0d 90 45 5c 00"), (0x59b058, "ff 25 e0 07 5c 00"),
            (0x512ae8, "50 ff 53 28"),
            (0x529a53, "8b 4d 08"), (0x529c74, "8b 4d 08"),
            (0x529555, "8a 45 0c"), (0x529693, "8a 45 0c"),
            (0x529561, "f3 aa"), (0x52969f, "f3 aa")):
        code(va, raw)


def ordinal(month, day):
    """The image always sums 28 for February, even when supplied February 29."""
    if (type(month) is not int or type(day) is not int or not 1 <= month <= 12 or
            not 1 <= day <= MONTHS[month-1]+(month == 2)):
        raise ValueError("invalid month or day")
    return sum(MONTHS[:month-1])+day


def window(day):
    if type(day) is not int or not 1 <= day <= 365:
        raise ValueError("expected the engine day number")
    offset = 180-abs(180-day)
    return 480-offset, 1020+offset


@dataclass(frozen=True)
class Light:
    plateau: bool
    scalar: float
    fill: int


def light(day, minute, *, narrow=False):
    """Model one weather call. Optionally round each arithmetic operation to float32."""
    start, end = window(day)
    if type(minute) is not int or not 0 <= minute < 1440:
        raise ValueError("expected a minute of day")
    op = single if narrow else float
    span = end-start
    elapsed = min(span, minute-start)  # No lower clamp in the writer.
    theta = single(op(ANGLE*elapsed)/span)
    plateau = -sin(op(ANGLE-theta)) <= -.2
    if plateau:
        scalar = .25
    else:
        scalar = 1.
        for distance, slope in ((elapsed, MORNING), (span-elapsed, EVENING)):
            if distance < 100:
                scalar = single(scalar-op((100-distance)*slope))
        scalar = max(FLOOR, scalar)
    return Light(plateau, scalar, int(op(op(1.-scalar)*255.)))


def codes(fill, weight, quality):
    """Distinct interior words for synthetic coverage from zero to full."""
    if type(fill) is not int or not 0 <= fill <= 255:
        raise ValueError("expected a fill byte")
    if type(quality) is not int or quality not in (1, 2):
        raise ValueError("expected an AA path")
    n = 4**quality
    return tuple(resolve([fill]*i+[0]*(n-i), weight) for i in range(n+1))


def interval(day):
    """Independent analytic estimate, checked minute by minute in sweep()."""
    start, end = window(day)
    inset = ceil((end-start)*asin(.2)/pi)
    return start+inset, end-inset


def sweep():
    """Compare two arithmetic models and the analytic interval across the calendar."""
    differences = []
    left, right = 0, 1439
    for day in range(1, 366):
        first, last = interval(day)
        left, right = max(left, first), min(right, last)
        for minute in range(1440):
            wide = light(day, minute)
            narrow = light(day, minute, narrow=True)
            if wide.plateau != narrow.plateau or wide.plateau != (first <= minute <= last):
                raise ValueError(f"branch mismatch at day {day}, minute {minute}")
            if wide.fill != narrow.fill:
                differences.append((day, minute, wide.fill, narrow.fill))
    return (left, right), differences


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    audit(verify_image(args.image))
    print("Verified weather writer, parser record and shadow consumer landmarks.")
    print("Day / window / plateau (inclusive minutes) / fill before, first, last, after")
    for day in (1, 90, 180, 270, 365):
        series = [light(day, m) for m in range(1440)]
        active = [m for m, x in enumerate(series) if x.plateau]
        first, last = active[0], active[-1]
        if len(active) != last-first+1:
            raise ValueError("non-contiguous plateau")
        print(day, window(day), (first, last),
              tuple(series[m].fill for m in (first-1, first, last, last+1)))
    shared, differences = sweep()
    print("Common interval", shared, "precision differences", len(differences),
          "as (offset from start, wider fill, narrower fill)",
          sorted({(m-window(d)[0], a, b) for d, m, a, b in differences}))
    gains = 0
    for weight in range(256):
        g1, q2 = codes(191, weight, 1), codes(191, weight, 2)
        if g1 != q2[::4]:
            raise ValueError("replicated blocks disagree")
        gains += len(set(g1)) < len(set(q2))
    print("Row weights with additional Q2 words at fill 191", gains, "of 256")
    for w in (64, 128, 255):
        print("Plateau row weight and distinct G1/Q2 words", w,
              *(len(set(codes(191, w, q))) for q in (1, 2)))


if __name__ == "__main__":
    main()
