"""Offline two-stage sampling for the wall and cracked mud 2 pilots."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from math import isfinite, log2
from pathlib import Path

import numpy as np

from ground_detail import audit, configurations
from hunt_conversion import layer_records
from hunt_mesh import LAYOUT, read_mesh
from hunt_view import verify_image
from mapped_mips import SITES
from mip_review import PILOTS, Review, review
import stx


DETAIL_HASH = "6314bec577118be1b4ce041b2de021217524d116de70607fd3598307566b73d1"
KEY = b"GroundTexture-Dt_ground--24-0"
BASE_TAGS = {b"TXT-DetailID": KEY, b"TXT-TSColorOp": b"Modulate",
             b"TXT-TSColorArg1": b"Texture", b"TXT-TSColorArg2": b"Diffuse"}
MUD_TAGS = {b"TXT-RSAlphaBlend": b"Yes", b"TXT-RSSrcBlend": b"SrcAlpha",
            b"TXT-RSDstBlend": b"InvSrcAlpha", b"TXT-TSAlphaOp": b"Modulate",
            b"TXT-TSAlphaArg1": b"Texture", b"TXT-TSAlphaArg2": b"Diffuse"}
DETAIL_TAGS = {b"TXT-TSIndex": b"1", b"TXT-TSColorOp": b"Modulate2x",
               b"TXT-TSColorArg1": b"Texture", b"TXT-TSColorArg2": b"Current",
               b"TXT-TSAlphaOp": b"SelectArg1", b"TXT-TSAlphaArg1": b"Diffuse"}


def check_tags(layout, expected):
    tags = layout.material_tags
    if (layout.fmt != "888" or tags.get(b"TXT-TSAddress", b"").lower() != b"wrap"
            or any(tags.get(k) != v for k, v in expected.items())):
        raise ValueError("unexpected ground material")


def load_detail(blob):
    if sha256(blob).hexdigest() != DETAIL_HASH:
        raise ValueError("unrecognized detail texture")
    layout = stx.parse(blob)
    check_tags(layout, DETAIL_TAGS)
    repeat = tuple(float(layout.material_tags[k]) for k in (b"TXT-RepeatU", b"TXT-RepeatV"))
    levels = tuple(np.asarray(stx.pixels(blob, layout, i)[0]) for i in range(len(layout.mips)))
    if repeat != (36., 36.) or [x.shape for x in levels] != [(n, n, 3) for n in (64, 32, 16, 8, 4)]:
        raise ValueError("unreviewed detail geometry")
    if not all(np.all(x == x[..., :1]) for x in levels):
        raise ValueError("expected neutral RGB detail")
    return Review(levels, None), repeat


def load_base(folder, after, stem):
    blob = (folder / (stem+".stx")).read_bytes()
    pair = review(blob, (after / (stem+".png")).read_bytes())
    if pair is None or pair.extra is None:
        raise ValueError(f"unavailable private pilot for {stem}")
    layout = stx.parse(blob)
    check_tags(layout, BASE_TAGS | (MUD_TAGS if stem == "cracked_mud2" else {}))
    if layout.material_tags.get(b"TXT-TSIndex", b"0") != b"0":
        raise ValueError("expected base stage zero")
    return pair


def coordinates(corners, repeat):
    """The vertex writer rounds the second pair to float32 before interpolation."""
    uv = np.asarray(corners, dtype=np.float32)
    if uv.shape[-2:] != (3, 2) or not np.isfinite(uv).all():
        raise ValueError("need three finite UV pairs")
    scale = np.asarray(repeat, dtype=np.float32)
    if scale.shape != (2,) or not np.isfinite(scale).all() or np.any(scale <= 0):
        raise ValueError("need two finite positive repeat factors")
    return SITES @ uv, SITES @ (uv*scale)


@dataclass(frozen=True)
class Layer:
    ids: np.ndarray
    uv: np.ndarray
    detail_uv: np.ndarray
    diffuse: np.ndarray
    alpha: np.ndarray
    first: bool


def vertex_rgb(rgb, weight, level):
    """004FE9D0, uniform test values for +472F8 and the vertex record byte."""
    if any(type(v) is not int or not 0 <= v <= 255 for v in (weight, level)):
        raise ValueError("expected byte weight and vertex level")
    source = np.asarray(rgb)
    if (source.dtype.kind not in "ui" or source.shape[-1:] != (3,)
            or np.any(source < 0) or np.any(source > 255)):
        raise ValueError("expected byte RGB triples")
    factor = 255-((weight*(255-level)) >> 8)
    return (source.astype(np.uint16)*factor) >> 8


def mapped(mesh, stem, repeat, attenuation=None):
    key = f"GroundTexture-{stem}--24-0"
    if key not in mesh.textures:
        return None
    texture, = (i for i, value in enumerate(mesh.textures) if value == key)
    ids, colors, uv, opacity = [], [], [], []
    for face, layer, tex, corners in layer_records(mesh):
        if tex != texture:
            continue
        if (mesh.face_codes[face] != 7 or layer != len(mesh.layers[face])-1
                or (layer == 0) != (stem == "wall_sides")):
            raise ValueError("expected last layer on a static code-7 face")
        ids.append(face)
        colors.append([tuple(rgb) for rgb, _, _, _ in corners])
        opacity.append([a for _, a, _, _ in corners])
        uv.append([(u, v) for _, _, u, v in corners])
    color = np.asarray(colors)
    if not np.all(color == color[..., :1]):
        raise ValueError("unexpected channel ordering dependency")
    if attenuation is not None:
        color = vertex_rgb(color, *attenuation)
    base_uv, detail_uv = coordinates(uv, repeat)
    return Layer(np.asarray(ids), base_uv, detail_uv, SITES @ color/255.,
                 (np.asarray(opacity) @ SITES.T)[..., None]/255., stem == "wall_sides")


def detail_lod(base_lod, width, detail_width, repeat):
    """Equal U/V repeat, square textures and isotropic screen footprint."""
    if not all(map(isfinite, (base_lod, width, detail_width, *repeat))) or not (
            len(repeat) == 2 and repeat[0] == repeat[1] and min(width, detail_width, *repeat) > 0):
        raise ValueError("unsupported footprint")
    return base_lod+log2(repeat[0]*detail_width/width)


def modulate(current, detail):
    """RGB code values in [0,255]. Stage 1 alpha is handled separately."""
    return np.clip(current*(2./255.)*detail, 0., 255.)


def material_pair(layer, pilot, detail, repeat, lod):
    """Return base and pilot contributions before and after the shared detail stage."""
    detail_level = detail_lod(lod, pilot.authored[0].shape[1], detail.authored[0].shape[1], repeat)
    texel = detail.sample(layer.detail_uv[..., 0], layer.detail_uv[..., 1], detail_level)
    u, v = layer.uv[..., 0], layer.uv[..., 1]
    original = Review(pilot.authored, None).sample(u, v, lod)*layer.diffuse
    candidate = pilot.sample(u, v, lod)*layer.diffuse
    return ((original, candidate), (modulate(original, texel), modulate(candidate, texel)))


def measure(layer, pilot, detail, repeat, lod):
    (a, b), (c, d) = material_pair(layer, pilot, detail, repeat, lod)
    if lod >= 0 and (not np.array_equal(a, b) or not np.array_equal(c, d)):
        raise ValueError("pilot changed an authored distance")
    delta = np.abs(c-d)*layer.alpha
    scores = delta.mean(axis=(1, 2))
    return dict(detail_lod=detail_lod(lod, pilot.authored[0].shape[1],
                                      detail.authored[0].shape[1], repeat),
                detail_only=float((np.abs(c-a)*layer.alpha).mean()),
                pilot_alone=float((np.abs(b-a)*layer.alpha).mean()),
                pilot_detail=float(delta.mean()), p95=float(np.percentile(delta, 95)),
                peak=float(delta.max()), face=int(layer.ids[scores.argmax()]) if scores.max() else None)


def inputs(image, incident):
    audit(verify_image(image))
    installed, trial = configurations(image, incident)
    home = image.parent / "Home"
    art = home / "2d art"
    after = Path(__file__).resolve().parents[2] / "Tools/stx/out/pilot01/after"
    detail, repeat = load_detail((art / "detail textures/Dt_ground.stx").read_bytes())
    bases = {name: load_base(art / "Ground textures", after, name) for name in PILOTS}
    return home, installed, trial, detail, repeat, bases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("incident", type=Path)
    args = parser.parse_args()
    home, installed, trial, detail, repeat, bases = inputs(args.image, args.incident)
    print("Repeat", repeat, "detail RGB mean / standard deviation")
    for m in detail.authored:
        print(m.shape[0], round(float(m.mean()), 5), round(float(m.std()), 5))
    for filename in LAYOUT:
        mesh = read_mesh(home / "maps" / filename, keep_face_data=True)
        for stem, pilot in bases.items():
            layer = mapped(mesh, stem, repeat)
            if layer is None:
                continue
            print(filename, stem, len(layer.ids), "faces, samples", layer.alpha.size,
                  "list requested installed / staged",
                  *(s.requested(0 if layer.first else 1) for s in (installed, trial)))
            for lod in (-3., -2., -1., -.5, 0., 1., 2., 4., 6.):
                result = measure(layer, pilot, detail, repeat, lod)
                print(lod, {k: round(v, 5) if isinstance(v, float) else v for k, v in result.items()})
            for level in (0, 255):
                shaded = mapped(mesh, stem, repeat, (128, level))
                result = measure(shaded, pilot, detail, repeat, -3.)
                print("Uniform vertex byte", level, "LOD -3 detail / pilot",
                      round(result["detail_only"], 5), round(result["pilot_detail"], 5))


if __name__ == "__main__":
    main()
