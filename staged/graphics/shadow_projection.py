"""Read-only shadow projection diagnostic using model extents and a flat receiver."""
import argparse
from hashlib import sha256
from itertools import product
from math import asin, fsum, isfinite
from pathlib import Path
from struct import iter_unpack, unpack_from

from hunt_sampling import single
from hunt_view import verify_image
from projection import BASE
from shadow_light import light
from shadow_rows import check_rows, factor, study

ANIMALS = ("dragonfly", "fish", "gastonia", "iguanadon", "lambeosaurus", "quetzalcoatlus",
           "styrachosaurus", "t_rex", "triceratops", "troodon", "utahraptor")
CORPUS = "d3b40ff5bc54a91f38633229e3752e12a2d71c27377eb721419cd2e227c3b90d"


def audit(data, dump):
    direction = check_rows(data, dump, check_projection=True)
    for site, target in ((0x5c4ae4+0x260, 0x510a00), (0x5c4ae4+0x268, 0x5115e0),
                         (0x4dff92, 0x5fce08), (0x4dffa4, 0x5fce0c), (0x4dffb6, 0x5fce10),
                         (0x50ab6e, 0x5fce08), (0x50ab68, 0x5fce0c), (0x50ab84, 0x5fce10),
                         (0x512f39, 0x260), (0x513089, 0x268), (0x51160f, 0x79e080),
                         (0x51166d, 0x43800000), (0x511693, 0x79e0b4), (0x5116b6, 0x79e070),
                         (0x511706, 0x79e060), (0x5117b1, 0x79e0c4), (0x511857, 0x5fd554),
                         (0x5fd554, 0x40000000), (0x5118dc, 0x79e050), (0x5118f8, 0x79e060),
                         (0x511911, 0x79e060), (0x5119b9, 0xdc), (0x5119be, 16)):
        if unpack_from("<I", data, site-BASE)[0] != target:
            raise ValueError(f"unexpected projection operand at {site:X}")
    return direction, unpack_from("<3f", data, 0x5fce08-BASE)


def bounds(points):
    columns = tuple(zip(*points, strict=True))
    if len(columns) != 3 or not all(all(map(isfinite, col)) for col in columns):
        raise ValueError("expected finite 3D coordinates")
    return tuple(map(min, columns)), tuple(map(max, columns))


def frame_sizes(data):
    """Read only through the SSMO frame records, following Native/assets.hpp."""
    offset = 0

    def take(n):
        nonlocal offset
        offset += n
        if offset > len(data):
            raise ValueError("short SSMO record")
        return memoryview(data)[offset-n:offset]

    def skip_name():
        take(unpack_from("<H", take(2))[0])

    magic, version, vertices, triangles, materials, count, _, groups, _ = unpack_from(
        "<4sI7H", take(22))
    if magic != b"SSMO" or version != 1 or not vertices or not count:
        raise ValueError("unsupported SSMO header")
    take(triangles*36)
    for _ in range(materials):
        take(4)
        skip_name()
    for _ in range(count):
        take(8)
        skip_name()
        take(groups)
        low, high = bounds(iter_unpack("<3f", take(vertices*12)))
        yield tuple(single(b-a) for a, b in zip(low, high))


def sizes(folder):
    digest = sha256()
    result = {}
    for name in ANIMALS:
        path = folder / (name + (".ssm" if name in ("dragonfly", "utahraptor") else ".SSM"))
        data = path.read_bytes()
        digest.update(name.encode()+sha256(data).digest())
        result[name] = tuple(frame_sizes(data))
    if digest.hexdigest() != CORPUS:
        raise ValueError("unexpected animal corpus")
    return result


def legacy_transform(point, matrix):
    """005BB840 groups the last product and translation before the final sum."""
    def component(col):
        x, y, z = (single(single(p)*c) for p, c in zip(point, col))
        return single(single(x+y)+single(z+col[3]))
    return tuple(map(component, zip(*matrix)))


def legacy_projection(box, origin, ray, direction):
    """Row-vector affine transform, omitting the invariant W column (0,0,0,1)."""
    low, high = box
    if (any(len(v) != 3 for v in (low, high, origin, ray)) or
            not all(map(isfinite, (*low, *high, *origin, *ray))) or
            any(a >= b for a, b in zip(low, high)) or abs(ray[1]) >= 1):
        raise ValueError("need a finite volume and nonpolar direction")
    a = asin(ray[1])
    cosine = direction(a)[1]
    if not cosine:
        raise ValueError("singular direction lookup")
    b = asin(min(1., max(-1., ray[0]/cosine)))
    sx, cx = direction(-a)
    sy, cy = direction(b)
    # Ry(b) @ Rx(-a). The Z sign of the input still matters to the eye.
    rotation = ((cy, single(sy*sx), single(sy*cx)),
                (0., cx, -sx),
                (-sy, single(cy*sx), single(cy*cx)))
    shift = tuple(single(single(256*d)-p) for p, d in zip(origin, ray))
    offset = []
    for column in zip(*rotation):
        x, y, z = (single(p*c) for p, c in zip(shift, column))
        offset.append(single(single(x+y)+z))
    view = (*rotation, tuple(offset))
    lo, hi = bounds(legacy_transform(p, view) for p in product(*zip(low, high)))
    span = (hi[0]-lo[0], hi[1]-lo[1], 2*hi[2]-lo[2])
    if not all(span):
        raise ValueError("singular shadow projection")
    scale = tuple(single(1/d) for d in span)
    # view @ (T(-lo) @ S), preserving both rounded translation products.
    rows = [tuple(single(c*s) for c, s in zip(row, scale)) for row in rotation]
    rows.append(tuple(single(single(t*s)-single(l*s)) for t, l, s in zip(offset, lo, scale)))
    return tuple(rows)


def projection(box, origin, ray, direction):
    """Offline alternative. Fit in local coordinates and retain a double world bias."""
    local = tuple(tuple(x-t for x, t in zip(p, origin, strict=True)) for p in box)
    matrix = legacy_projection(local, (0., 0., 0.), ray, direction)
    bias = tuple(fsum([col[3], *(-x*c for x, c in zip(origin, col))]) for col in zip(*matrix))
    return (*matrix[:3], bias)


def transform(point, matrix):
    """Apply the alternative matrix without rounding away its compensated bias."""
    return tuple(single(fsum([col[3], *(p*c for p, c in zip(point, col))]))
                 for col in zip(*matrix))


def planes(matrix):
    """Unnormalized coefficients starting at descriptor +11C for hunt_receivers.build."""
    return tuple(tuple(single(w+sign*row[i]) for w, row in zip((0, 0, 0, 1), matrix))
                 for i, sign in ((0, -1), (0, 1), (1, 1), (1, -1), (2, 1), (2, -1)))


def flat_hits(box, ray):
    """Synthetic infinite line intersections at the low Y. No terrain hit filtering."""
    low, high = box
    if not ray[1]:
        raise ValueError("parallel to ground")
    def hit(p):
        t = single((low[1]-p[1])/ray[1])
        return tuple(single(x+single(t*d)) for x, d in zip(p, ray))
    return bounds(hit(p) for p in product(*zip(low, high)))


def caster(size, turned):
    # Native viewer takes model Z as height. Compare horizontal spans at two yaws.
    x, y, h = size
    if turned:
        x, y = y, x
    return ((-x/2, 0., -y/2), (x/2, h, y/2))


def probe(size, turned, ray, direction):
    box = caster(size, turned)
    matrix = legacy_projection(box, (0., 0., 0.), ray, direction)
    axis = tuple(row[1] for row in matrix)
    return factor(*flat_hits(box, ray), axis[:3], axis[3])


def compare(volume, receiver, center, ray, direction):
    """Compare two arithmetic paths on identical supplied world coordinates."""
    matrix = legacy_projection(volume, center, ray, direction)
    axis = tuple(row[1] for row in matrix)
    reference = factor(*receiver, axis[:3], axis[3])
    local = projection(volume, center, ray, direction)
    top = max(transform(p, local)[1] for p in product(*zip(*receiver)))
    return reference, min(1., max(0., top))


def translation_study(models, ray, direction, origin):
    """Keep hit membership fixed. Compare rounded world inputs with a local fit."""
    def move(pair, rounded):
        return tuple(tuple(single(x+t) if rounded else x+t for x, t in zip(p, origin))
                     for p in pair)

    result = []
    for frames in models.values():
        for size in frames:
            for turned in (False, True):
                box = caster(size, turned)
                hits = flat_hits(box, ray)

                a, b = compare(box, hits, (0., 0., 0.), ray, direction)
                c, d = compare(move(box, True), move(hits, True), origin, ray, direction)
                _, e = compare(move(box, False), move(hits, False), origin, ray, direction)
                result.append(tuple((abs(x-y), int(64*x) != int(64*y))
                                    for x, y in ((a, c), (b, d), (b, e))))
    return tuple((max(d for d, _ in runs), sum(changed for _, changed in runs))
                 for runs in zip(*result))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    direction, disk = audit(verify_image(args.image), args.dump)
    models = sizes(args.image.parent / "Home/models/animals")
    fill = light(180, 720).fill
    print("Synthetic flat ground, fill", fill, "models", len(models))
    for label, ray in (("disk", disk), ("incident", direction.shadow_direction)):
        print(label, ray)
        for turned in (False, True):
            samples = [probe(size, turned, ray, direction)
                       for frames in models.values() for size in frames]
            print("yaw", 90*turned, "N", len(samples), "factor range", min(samples), max(samples),
                  "at 1", samples.count(1.))
            if label == "incident":
                if ray[0] != 0 or ray[1] != -ray[2] or ray[1] <= 0:
                    raise ValueError("closed form requires the saved 45-degree direction")
                spans = ((size[int(not turned)], size[2])
                         for frames in models.values() for size in frames)
                error = max(abs(f-z/(z+h)) for f, (z, h) in zip(samples, spans, strict=True))
                print("max absolute difference from Z/(Z+height)", error)
                if error > 1e-4:
                    raise ValueError("flat-ground analytic cross-check failed")
                rex = probe(models["t_rex"][0], turned, ray, direction)
                print("t_rex frame 0", rex, "extra-code rows at 64", study(64, rex, fill)[2])
            for side in (16, 32, 64):
                gains = [study(side, f, fill)[2] for f in samples]
                print("side", side, "extra-code rows", min(gains), max(gains),
                      "frames with zero", gains.count(0))
        print("shift (768,128,768), (max factor change, 64-row count changes)",
              "legacy / local with rounded inputs / local with full inputs",
              translation_study(models, ray, direction, (768., 128., 768.)))


if __name__ == "__main__":
    main()
