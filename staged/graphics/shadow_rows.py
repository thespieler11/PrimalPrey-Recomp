"""Model the original per-row shadow weighting from supplied corner bounds."""
import argparse
from functools import lru_cache
from itertools import product
from math import isfinite
from pathlib import Path

from hunt_sampling import Direction, single
from hunt_view import verify_image
from projection import BASE
from shadow_light import audit, codes, light


def check_rows(data, dump, *, check_projection=False):
    audit(data)
    direction = Direction(dump, check_shadow=True, check_projection=check_projection)
    for site, raw in (
            (0x5bb250, "0f 10 39 0f 10 32 0f 59 fe"),
            (0x5bb263, "f3 0f 58 fd f3 0f 58 fe"),
            (0x5bdb18, "db f1 db d1 d9 c9 df c0 c2 08 00"),
            (0x5bdb88, "db f1 da c1 d9 c9 df c0 c2 08 00"),
            (0x513058, "c7 44 24 4c 00 00 00 00"),
            (0x51311f, "ff 15 a8 e0 79 00 d8 86 10 01 00 00"),
            (0x513139, "ff 15 e8 e0 79 00 8b 44 24 50 d9 5c 24 4c 40 83 f8 08"),
            (0x513159, "68 00 00 80 3f 51 ff 15 e4 e0 79 00"),
            (0x5128f1, "d8 8c 24 c0 02 00 00 e8 5b 87 08 00"),
            (0x51291d, "db 44 24 14 dc 0d 90 45 5c 00 d8 8c 24 c0 02 00 00 d9 c1 de f9"),
            (0x51293b, "66 89 07"), (0x512957, "3b df 7d 18"),
            (0x5129bc, "8d 84 24 b4 00 00 00 8b 11 50 ff 52 0c"),
            (0x529e84, "89 81 38 40 00 00"), (0x529aae, "8a 1c 47"), (0x529cc7, "8a 1c 43")):
        block = bytes.fromhex(raw)
        if data[site-BASE:site-BASE+len(block)] != block:
            raise ValueError(f"unexpected row operand at {site:X}")
    return direction


def factor(low, high, axis, bias):
    """Maximum of eight transformed corner coordinates clamped to [0, 1]."""
    if (not all(len(v) == 3 for v in (low, high, axis)) or
            not all(map(isfinite, (*low, *high, *axis, bias))) or
            any(a > b for a, b in zip(low, high))):
        raise ValueError("expected ordered, finite 3D bounds and transform")
    result = 0.
    for point in product(*zip(low, high)):
        x, y, z = (single(single(p)*single(a)) for p, a in zip(point, axis))
        dot = single(single(x+y)+z)
        result = max(result, single(dot+single(bias)))
    return min(1., result)


def weights(side, scale):
    """Table rows, including the two outer rows skipped during the AA resolve."""
    if (type(side) is not int or side not in (16, 32, 64) or
            type(scale) not in (float, int) or not 0 <= scale <= 1):
        raise ValueError("expected an original slot side and a scale in [0, 1]")
    scale = single(scale)
    count = int(side*scale)
    return tuple(int(i*255*scale/count) for i in reversed(range(count))) + (0,)*(side-count)


@lru_cache(maxsize=256, typed=True)
def word_counts(fill, weight):
    g1, q2 = (codes(fill, weight, q) for q in (1, 2))
    if q2[::4] != g1:
        raise ValueError("equal sample fractions gave different words")
    return len(set(g1)), len(set(q2))


def study(side, scale, fill):
    """Compare possible lookup words per interior row with binary fill samples."""
    table = weights(side, scale)[1:-1]
    extra = 0
    peaks = [0, 0]
    for weight in table:
        counts = word_counts(fill, weight)
        peaks = list(map(max, peaks, counts))
        extra += counts[1] > counts[0]
    return max(table), tuple(peaks), extra, len(table)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    check_rows(verify_image(args.image), args.dump)
    fill = light(180, 720).fill
    print("Synthetic fill", fill, "side / factor / peak row byte / peak G1,Q2 words /",
          "rows with more Q2 words / interior rows")
    for side in (16, 32, 64):
        for scale in (.25, .5, .75, 1.):
            print(side, scale, *study(side, scale, fill))


if __name__ == "__main__":
    main()
