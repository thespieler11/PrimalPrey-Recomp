"""Private CPU review of a 2x magnification layer above an intact STEX mip chain."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from io import BytesIO
from math import floor, isfinite
from pathlib import Path

import numpy as np
from PIL import Image

import stx

# Private pilot01 inputs. Recognition here confers no runtime or distribution approval.
PILOTS = {
    "wall_sides": ("0c694807352226538f8685ca097553ddb3af5fb30d5799203f6b2427df687dab",
                   "f064c038fc0d3b4f41d967edb19efa67b6f5b5c0f676dbb2fc2fa5639ad7f706"),
    "cracked_mud2": ("ec0d0160b2fbe4c7cb589609b82db149108c22e8ba1f1c9c1ed092269c4b98aa",
                     "6da43695e5de9bf5788d276d7c3ae98223c9556566f00d6844027b4bc9a695b7"),
}
QUAD = ((1., 0.), (0., 0.), (0., 1.), (1., 1.))


def bilinear(level, u, v):
    """Wrapped normalized UVs, texel centers at (index + 0.5)/size, RGB code values."""
    h, w = level.shape[:2]
    x = np.remainder(np.asarray(u, dtype=np.float64), 1.)*w-.5
    y = np.remainder(np.asarray(v, dtype=np.float64), 1.)*h-.5
    if not np.isfinite(x).all() or not np.isfinite(y).all():
        raise ValueError("nonfinite texture coordinate")
    i, j = np.floor(x).astype(np.int64), np.floor(y).astype(np.int64)
    fx, fy = (x-i)[..., None], (y-j)[..., None]

    def row(index):
        a, b = level[index % h, i % w], level[index % h, (i+1) % w]
        return a*(1.-fx)+b*fx

    return row(j)*(1.-fy)+row(j+1)*fy


@dataclass(frozen=True)
class Review:
    authored: tuple
    extra: np.ndarray | None

    def sample(self, u, v, lod):
        """LOD is relative to original dimensions. Never renumber original levels."""
        if not isfinite(lod):
            raise ValueError("nonfinite LOD")
        if lod < 0 and self.extra is not None:
            weight = min(1., -lod)
            high = bilinear(self.extra, u, v)
            if weight == 1:
                return high
            return weight*high+(1.-weight)*bilinear(self.authored[0], u, v)
        level = min(max(0., lod), len(self.authored)-1)
        index = floor(level)
        value = bilinear(self.authored[index], u, v)
        f = level-index
        if f == 0:
            return value
        return (1.-f)*value+f*bilinear(self.authored[index+1], u, v)


def review(blob, png):
    """Return None to defer unrelated assets to their original loader."""
    key = sha256(blob).hexdigest()
    expected = next((p for s, p in PILOTS.values() if s == key), None)
    if expected is None:
        return None
    layout = stx.parse(blob)
    if (layout.fmt != "888" or layout.region_points != (QUAD,) or
            layout.tags.get(b"Externalized") == b"Yes"):
        return None
    levels = tuple(np.asarray(stx.pixels(blob, layout, i)[0]) for i in range(len(layout.mips)))
    original = Review(levels, None)
    if png is None or sha256(png).hexdigest() != expected:
        return original
    with Image.open(BytesIO(png), formats=["PNG"]) as image:
        w, h = layout.mips[0][:2]
        if image.mode != "RGB" or image.size != (w*2, h*2) or image.n_frames != 1:
            return original
        return Review(levels, np.asarray(image))


def reference(blob, layout, u, v, lod):
    """Independent scalar control reading the original BGR bytes directly."""
    def read(i):
        w, h, offset, _ = layout.mips[i]
        x, y = u*w-.5, v*h-.5
        result = np.zeros(3)
        for ix in (floor(x), floor(x)+1):
            for iy in (floor(y), floor(y)+1):
                pos = offset+3*((iy % h)*w+ix % w)
                rgb = np.array([blob[pos+2], blob[pos+1], blob[pos]])
                result += rgb*((1-abs(ix-x))*(1-abs(iy-y)))
        return result

    level = min(max(0., lod), len(layout.mips)-1)
    i = floor(level)
    if i == len(layout.mips)-1:
        return read(i)
    return read(i)*(1-(level-i))+read(i+1)*(level-i)


def pan(chain):
    """Per-channel change over all quarter-pixel phases within one source texel."""
    h, w = chain.authored[0].shape[:2]
    u = np.arange(w*4)/(w*4)
    v = np.arange(h*4)[:, None]/(h*4)
    samples = np.empty((4*h, 4*w, 3), dtype=np.float32)
    for i in range(0, len(v), 32):
        samples[i:i+32] = chain.sample(u, v[i:i+32], -1.)
    for axis, index in (("X", 1), ("Y", 0)):
        delta = np.abs(samples-np.roll(samples, -1, axis=index))
        yield axis, float(delta.mean()), float(np.percentile(delta, 95)), float(delta.max())


def check(name, folder, pilot):
    blob = (folder / (name+".stx")).read_bytes()
    path = pilot / "after" / (name+".png")
    png = path.read_bytes() if path.is_file() else None
    chain = review(blob, png)
    if chain is None or chain.extra is None:
        raise ValueError(f"{name} review disabled. Check private source and pilot01 hashes.")
    layout = stx.parse(blob)
    for rgb, (w, h, offset, _) in zip(chain.authored, layout.mips, strict=True):
        if rgb[:, :, ::-1].tobytes() != blob[offset:offset+w*h*3]:
            raise ValueError("original BGR payload changed")
    control = Review(chain.authored, None)
    # One repeated tile plus the exact wrap line, including negative UVs.
    coords = np.arange(-1, 258, dtype=np.float64)/256.
    for lod in [i/4 for i in range(4*len(chain.authored)+1)]:
        if not np.array_equal(chain.sample(coords, coords[:, None], lod),
                              control.sample(coords, coords[:, None], lod)):
            raise ValueError(f"original sample changed at LOD {lod}")
        for u, v in ((0., 0.), (-.25, .375), (1., 1.), (1.5, -.5), (1/512, 511/512)):
            if not np.array_equal(chain.sample(u, v, lod), reference(blob, layout, u, v, lod)):
                raise ValueError(f"source byte reference disagrees at LOD {lod}")
    print(name, "authored", len(chain.authored), "levels,", sum(l.nbytes for l in chain.authored),
          "bytes, extra", chain.extra.nbytes, "bytes")
    # Sample all candidate texel centers at equal UVs, then measure the blend.
    uv = (np.arange(chain.extra.shape[0], dtype=np.float64)+.5)/chain.extra.shape[0]
    near = chain.sample(uv, uv[:, None], -1.)
    base = control.sample(uv, uv[:, None], -1.)
    if not np.array_equal(near, chain.extra):
        raise ValueError("candidate texel centers do not align")
    for lod in (-1., -.75, -.5, -.25, 0.):
        blend = chain.sample(uv, uv[:, None], lod)
        if not np.array_equal(blend, base+(near-base)*(-lod)):
            raise ValueError("unexpected trilinear transition")
        delta = np.abs(blend-base)
        print("LOD", lod, "mean / 95th / peak channel difference",
              *(round(float(n), 4) for n in (delta.mean(), np.percentile(delta, 95), delta.max())))
    for label, sample in (("original", control), ("pilot", chain)):
        for axis, *values in pan(sample):
            print(label, axis, "quarter-texel pan mean / 95th / peak",
                  *(round(n, 4) for n in values))
    return chain


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("home", type=Path)
    args = parser.parse_args()
    for name in PILOTS:
        check(name, args.home / "2d art/Ground textures", Path(__file__).parent / "out/pilot01")


if __name__ == "__main__":
    main()
