"""Sample two pinned texture pilots at file-layer UVs. No game writes or rendering."""
import argparse
from itertools import groupby
from pathlib import Path

import numpy as np

from hunt_conversion import layer_records
from hunt_mesh import LAYOUT, read_mesh
from mip_review import PILOTS, Review, review

# Seven equal-weight probes per file triangle. Include all boundaries.
SITES = np.array(((1, 0, 0), (0, 1, 0), (0, 0, 1), (.5, .5, 0), (0, .5, .5),
                  (.5, 0, .5), (1/3, 1/3, 1/3)))


def samples(mesh, name):
    """Match the whole texture key. Interpolate before wrapping, including negative UVs."""
    key = f"GroundTexture-{name}--24-0"
    if key not in mesh.textures:
        return
    texture, = (i for i, value in enumerate(mesh.textures) if value == key)
    for face, group in groupby(layer_records(mesh), key=lambda entry: entry[0]):
        layers = list(group)
        for _, index, tex, corners in layers:
            if tex != texture:
                continue
            a, u, v = (SITES @ np.array(col) for col in zip(*(c[1:] for c in corners)))
            weight = a/255.
            # Hypothetical contribution if later layers use straight source-over.
            for _, _, _, later in layers[index+1:]:
                weight *= 1.-(SITES @ [c[1] for c in later])/255.
            yield face, index, u, v, a, weight


def report(mesh, name, pilot):
    rows = list(samples(mesh, name))
    if not rows:
        return None
    if pilot is None or pilot.extra is None:
        raise ValueError("pilot unavailable for matched texture")
    faces, layers, *arrays = zip(*rows)
    u, v, alpha, weight = map(np.asarray, arrays)
    control = Review(pilot.authored, None)
    for lod in (0., .5, 1., 2.25, 5.75, 6., 7.):
        if not np.array_equal(pilot.sample(u, v, lod), control.sample(u, v, lod)):
            raise ValueError("authored samples changed")
    delta = np.abs(pilot.sample(u, v, -1.)-control.sample(u, v, -1.))
    weighted = delta*weight[..., None]
    strongest = int(np.argmax(weighted.mean(axis=(1, 2))))
    linked = set().union(*mesh.cells)
    return dict(triangles=len(rows), linked=sum(i in linked for i in faces),
                layers=sorted(set(layers)), probes=alpha.size, mean_alpha=float(alpha.mean()),
                mean_weight=float(weight.mean()), raw_mean=float(delta.mean()),
                weighted_mean=float(weighted.mean()), weighted_p95=float(np.percentile(weighted, 95)),
                strongest_face=faces[strongest], strongest_mean=float(weighted[strongest].mean()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("home", type=Path)
    args = parser.parse_args()
    after = Path(__file__).resolve().parents[2] / "Tools/stx/out/pilot01/after"
    pilots = {key: review((args.home / "2d art/Ground textures" / (key+".stx")).read_bytes(),
                          (after / (key+".png")).read_bytes()) for key in PILOTS}
    for filename in LAYOUT:
        mesh = read_mesh(args.home / "maps" / filename, keep_face_data=True)
        for name, pilot in pilots.items():
            print(filename, name, report(mesh, name, pilot))


if __name__ == "__main__":
    main()
