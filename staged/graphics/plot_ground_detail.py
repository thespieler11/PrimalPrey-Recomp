"""Numeric material diagnostic. Uses no captured frames or exported art."""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont
from detail_samples import inputs, mapped, measure
from hunt_mesh import read_mesh
from plot_hunt_view import HERE, INK, SECONDARY, TEAL, ORANGE


def chart(image, incident):
    home, _, _, detail, repeat, bases = inputs(image, incident)
    canvas = Image.new("RGB", (3000, 1680), "#f4f8fa")
    draw = ImageDraw.Draw(canvas)

    def box(x, y, w, h, color):
        if w > 0:
            draw.rectangle((2*x, 2*y, 2*(x+w), 2*(y+h)), fill=color)

    def label(x, y, s, size=20, color=INK, bold=False, anchor="lt"):
        path = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        font = ImageFont.truetype(str(path), 2*size)
        draw.text((2*x, 2*y), s, font=font, fill=color, anchor=anchor)

    label(56, 37, "PRIMAL PREY     /     OFFLINE MATERIAL DIAGNOSTIC", 18, TEAL, True)
    label(54, 78, "Keep ground detail fixed when comparing textures", 45, bold=True)
    label(56, 151, "Mean absolute change per RGB channel (0–255), weighted by corner opacity. Each panel has its own scale.",
          23, SECONDARY)
    for i, (color, caption) in enumerate(((TEAL, "Enable detail on the original"),
                                          (ORANGE, "Swap in the pilot with detail enabled"))):
        box(56+460*i, 211, 32, 16, color)
        label(102+460*i, 219, caption, 21, color, True, "lm")
    for i, (filename, key, name, limit) in enumerate((
            ("trophy_gallery.ZON", "wall_sides", "Gallery wall", 9),
            ("cretaceous24.zon", "cracked_mud2", "Hunt mud", 2))):
        mesh = read_mesh(home / "maps" / filename, keep_face_data=True)
        layer = mapped(mesh, key, repeat)
        x = 56+708*i
        box(x, 266, 680, 433, "white")
        label(x+22, 288, name, 28, bold=True)
        label(x+652, 296, f"{len(layer.ids):,} triangles", 19, SECONDARY, anchor="rt")
        for j, lod in enumerate((-3, -2, -1, 0)):
            y = 371+87*j
            label(x+22, y, f"LOD {lod}", 19, SECONDARY, True, "lm")
            result = measure(layer, bases[key], detail, repeat, lod)
            for dy, field, color in ((-14, "detail_only", TEAL), (14, "pilot_detail", ORANGE)):
                value = result[field]
                if not 0 <= value <= limit:
                    raise ValueError("measurement outside panel scale")
                width = round(445*value/limit)
                box(x+119, y+dy-8, 445, 16, "#eef3f5")
                box(x+119, y+dy-8, width, 16, color)
                label(x+652, y+dy, f"{value:.3f}", 19, color, True, "rm")
        label(x+119, 670, "0", 16, SECONDARY, anchor="mm")
        label(x+564, 670, str(limit), 16, SECONDARY, anchor="mm")
    label(56, 735, "LOD 0 uses the original 256 px level. Negative values model closer views. Both pilots remain on hold.",
          22, bold=True)
    label(56, 780, "Seven probes per triangle with stored diffuse colors. The model excludes runtime lighting and screen coverage.",
          21, SECONDARY)
    return canvas.resize((1500, 840), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("incident", type=Path)
    args = parser.parse_args()
    destination = HERE.parents[1] / "Docs/graphics/samples/ground-detail.png"
    output = chart(args.image, args.incident)
    with destination.open("xb") as f:
        output.save(f, "PNG")
    print(destination)
