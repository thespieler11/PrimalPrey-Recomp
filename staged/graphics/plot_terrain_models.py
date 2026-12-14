"""Bright diagnostic of placement choices. No game art or geometry export."""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

from plot_hunt_view import HERE, INK, SECONDARY, TEAL, ORANGE
from terrain_models import PREFIX, audit, corpus, intervals, ranges, verify_image


def chart(image, dump):
    scale = audit(verify_image(image), dump)
    home = image.parent/"Home"
    catalog = corpus(home)
    maps = ranges(home, catalog)
    hunts = maps["cretaceous24.zon"]
    gallery = maps["trophy_gallery.ZON"]
    if maps["cretaceous13.zon"] != hunts or set(hunts) != set(catalog):
        raise ValueError("expected equal hunt size choices for the reviewed models")
    canvas = Image.new("RGB", (3200, 2192), "#f4f8fa")
    draw = ImageDraw.Draw(canvas)

    def label(x, y, text, size=20, color=INK, bold=False, anchor="lm"):
        path = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        font = ImageFont.truetype(str(path), size*2)
        draw.text((2*x, 2*y), text, font=font, fill=color, anchor=anchor)

    def box(x, y, w, h, color):
        draw.rectangle((2*x, 2*y, 2*(x+w)-1, 2*(y+h)-1), fill=color)

    label(56, 44, "PRIMAL PREY     /     OFFLINE TERRAIN DIAGNOSTIC", 18, TEAL, True)
    label(54, 103, "Placement sizes and terrain shading radii", 45, bold=True)
    label(56, 160, "Bars show allowed size bytes. Gaps mark excluded sizes. Numbers show the smallest and largest modeled radii.",
          23, SECONDARY)
    label(65, 235, "Model", 23, bold=True)
    label(65, 271, "By maximum hunt radius", 17, SECONDARY)
    for x, name, color in ((327, "Both hunts", TEAL), (960, "Trophy gallery", ORANGE)):
        label(x, 235, name, 23, color, True)
        for n in (0, 64, 128, 192, 255):
            label(x+1.5*n, 271, str(n), 16, SECONDARY, anchor="mm")
        label(x+567, 271, "Radius extrema", 17, SECONDARY, anchor="rm")
    keys = sorted(hunts, key=lambda k: catalog[k].radius(scale, max(hunts[k])), reverse=True)
    for index, key in enumerate(keys):
        y = 319+46*index
        box(48, y-22, 1504, 44, "white" if index % 2 == 0 else "#f9fcfc")
        name = key[len(PREFIX):-4].decode().replace("_", " ").capitalize()
        label(65, y, name, 20, bold=True)
        for x, values, color in ((327, hunts[key], TEAL), (960, gallery.get(key), ORANGE)):
            if not values:
                label(x, y, "No primary choice", 17, SECONDARY)
                continue
            box(x, y-7, 384, 14, "#e5eef1")
            for first, last in intervals(values):
                box(x+1.5*first, y-7, 1.5*(last-first+1), 14, color)
            lo, hi = (catalog[key].radius(scale, n) for n in (min(values), max(values)))
            label(x+567, y, f"{lo:.2f} – {hi:.2f}", 18, color, True, "rm")
    label(56, 998, "The same 14 models yield 1,460 model and size pairs per hunt. The gallery uses 556 pairs across seven models.",
          21, bold=True)
    label(56, 1044, "Radii are in parser units at scale 16. Actual placements and visible shading remain unverified.",
          20, SECONDARY)
    return canvas.resize((1600, 1096), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    path = HERE.parents[1] / "Docs/graphics/samples/terrain-models.png"
    result = chart(args.image, args.dump)
    with path.open("xb") as f:
        result.save(f, "PNG")
    print(path)
