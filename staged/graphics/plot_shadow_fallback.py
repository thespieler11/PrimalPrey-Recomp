"""Plot private, numeric shadow diagnostics from the offline reader. No captures."""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

from hunt_mesh import read_mesh
from hunt_view import verify_image
from plot_hunt_view import HERE, INK, ORANGE, SECONDARY, TEAL
from shadow_fallback import audit, compare_order, probes, scaled, sizes


def chart(raw, height, scale):
    mesh = scaled(raw, scale)
    rows = tuple(probes(mesh, height*scale))
    at_scale = {r.face: r for r in rows}
    witness = at_scale[7342]
    unit = next(r for r in probes(raw, height) if r.face == witness.face)
    sample = at_scale[18628]
    counts, _, _ = compare_order(mesh, rows)
    multiple = sum(len(r.hits) > 1 for r in rows)
    later = counts["higher later"]
    image = Image.new("RGB", (3000, 1880), "#f2f7f8")
    draw = ImageDraw.Draw(image)
    blue, grey = "#286496", "#6a7884"

    def pt(x, y):
        return round(x*2), round(y*2)

    def label(x, y, text, size=20, color=INK, bold=False, anchor="lt"):
        face = "segoeuib.ttf" if bold else "segoeui.ttf"
        font = ImageFont.truetype(str(Path("C:/Windows/Fonts") / face), size*2)
        draw.text(pt(x, y), text, fill=color, font=font, anchor=anchor)

    def dot(x, y, color, r=7):
        draw.ellipse((pt(x-r, y-r), pt(x+r, y+r)), fill=color)

    def line(x, y, end, color, width=2):
        draw.line((pt(x, y), pt(end, y)), fill=color, width=width*2)

    label(56, 38, "PRIMAL PREY     /     SHADOW DIAGNOSTIC     /     CRETACEOUS 13", 18, TEAL, True)
    label(1444, 38, "OFFLINE MODEL     •     SYNTHETIC STARTS", 17, SECONDARY, True, "rt")
    label(54, 84, "Where does the fallback find a surface?", 46, INK, True)
    label(56, 156, "The same 600-unit search covers very different distances after the terrain is scaled.",
          25, SECONDARY)
    for top, bottom in ((216, 486), (506, 850)):
        draw.rounded_rectangle((pt(54, top), pt(1446, bottom)), radius=24, fill="white")

    label(88, 244, "01    /    Target 7342", 23, TEAL, True)
    label(1412, 248, "Distance along −Z in map units", 19, SECONDARY, anchor="rt")
    x0, x1 = 375, 1385
    for distance in (0, 150, 300, 450, 600):
        x = x0+(x1-x0)*distance/600
        draw.line((pt(x, 313), pt(x, 455)), fill="#d9e3e8", width=3)
        label(x, 297, str(distance), 17, SECONDARY, anchor="mm")
    for row, factor, y, color, title in ((unit, 1., 350, ORANGE, "Raw geometry"),
                                        (witness, scale, 427, TEAL, "Parser setup")):
        distance = 600/factor
        x = x0+(x1-x0)*distance/600
        label(88, y-21, title, 21, INK, True)
        label(88, y+9, f"{factor:g}× scale", 18, SECONDARY)
        line(x0, y, x, color, 5)
        dot(x0, y, INK, 5)
        dot(x, y, color)
        label(x-12 if factor == 1 else x+20, y-16 if factor == 1 else y,
              f"{distance:g} map units    /    cell {row.end}    /    face {row.hits[0][0]}",
              19, color, True, "rb" if factor == 1 else "lm")

    label(88, 536, "02    /    Target 18628", 23, TEAL, True)
    label(1412, 540, f"{scale:g}× scale     •     cell {sample.end}     •     height in parser units",
          19, SECONDARY, anchor="rt")
    label(88, 587, "Five accepted faces at three heights", 26, INK, True)
    variants = (("Dirt", ORANGE), ("Water", blue), ("Transparent", grey))
    heights = sorted(set(y for _, y in sample.hits), reverse=True)
    for (material, color), y in zip(variants, heights, strict=True):
        ids = [f for f, value in sample.hits if value == y]
        if not all(material.lower() in mesh.textures[mesh.layers[f][0]].lower() for f in ids):
            raise ValueError("unexpected first-layer texture name")
        top = 652+147*(heights[0]-y)/(heights[0]-heights[-1])
        label(90, top, f"{y:,.2f}", 19, SECONDARY, anchor="lm")
        line(198, top, 325, color, 4)
        dot(255, top, color)
        label(352, top, material, 21, color, True, "lm")
        label(530, top, ", ".join(map(str, ids)), 20, INK, anchor="lm")
        if sample.hits[0][0] in ids:
            label(716, top, "First hit", 18, blue, True, "lm")

    draw.line((pt(843, 587), pt(843, 813)), fill="#d9e3e8", width=3)
    label(889, 599, f"{later} of {multiple}", 46, INK, True)
    label(890, 673, "multi-hit probes had a higher surface", 23)
    label(890, 709, "later in the list. Picking the highest", 23)
    label(890, 745, "would change those contacts.", 23)
    label(890, 797, f"Sample covers {len(rows):,} conditional endpoints.", 18, SECONDARY)
    label(56, 883, "Texture names identify file layers. Actual shadow visibility and the active scale remain unverified.",
          20, SECONDARY)
    return image.resize((1500, 940), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    scale = audit(verify_image(args.image), args.dump)
    home = args.image.parent / "Home"
    height = sizes(home / "models/animals")["t_rex"][0][2]
    plot = chart(read_mesh(home / "maps/cretaceous13.zon"), height, scale)
    destination = HERE.parents[1] / "Docs/graphics/samples/shadow-fallback.png"
    with destination.open("xb") as output:
        plot.save(output, "PNG")
    print(destination)
