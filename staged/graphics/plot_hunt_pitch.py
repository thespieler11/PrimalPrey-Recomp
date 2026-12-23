"""Plot one synthetic pose from the pinned hunt data. No game art or live capture."""
import argparse
from pathlib import Path
from math import radians
from PIL import Image, ImageDraw, ImageFont

from hunt_pitch import REF, View, candidate, footprint, legacy, read_scene, sample_grid, tiles
from plot_hunt_view import HERE, INK, TEAL, SECONDARY, ORANGE


def chart(scene, direction):
    pos = (32., 32.)
    cell = 33*64+35
    ref, wide = View(scene.fov, REF), View(scene.fov, 16/9)
    args = (scene.span, scene.size, pos, 0)
    old = set(sample_grid(direction, scene.fov, *args))
    both = old.union(sample_grid(direction, wide.half_angle*2, *args))
    base, goal = [footprint(v, scene, direction, 45, 0, 0, None) for v in (ref, wide)]
    short = footprint(wide, scene, direction, 45, 0, 0, (-1, 1))
    if (tiles(goal, *scene.size, pos, 0) - both != {cell} or
            cell in tiles(base, *scene.size, pos, 0) or cell in tiles(short, *scene.size, pos, 0)):
        raise ValueError("pose no longer matches the plotted example")

    x, y, z = 3.01, 4.30, 1.99
    s, c = direction(radians(45))
    depth, vertical = y*s+z*c, y*c-z*s
    mx, my = candidate(legacy(scene.fov, REF), wide.aspect)
    u, v = mx*x/depth, my*vertical/depth
    if not (.75 < u < 1 and 0 < v < 1 and scene.near < depth*scene.spacing < scene.far):
        raise ValueError("point did not land in the wider view")

    k = 2
    canvas = Image.new("RGB", (k*1540, k*916), "#f4f8fa")
    draw = ImageDraw.Draw(canvas)
    blue = "#1964ae"

    def xy(a, b):
        return round(a*k), round(b*k)

    def box(a, b, w, h, fill, stroke=None):
        draw.rectangle((*xy(a, b), *xy(a+w, b+h)), fill=fill, outline=stroke, width=k*2)

    def label(a, b, msg, pt=20, color=INK, bold=False, anchor="lt"):
        font = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        draw.text(xy(a, b), msg, font=ImageFont.truetype(str(font), k*pt),
                  anchor=anchor, fill=color)

    def dot(a, b, color):
        draw.ellipse((*xy(a-6, b-6), *xy(a+6, b+6)), fill=color, outline="white", width=2*k)

    label(54, 44, "PRIMAL PREY    /    OFFLINE DIAGNOSTIC     •     SYNTHETIC CAMERA", 18, TEAL, True)
    label(52, 88, "A tilted camera can see beyond the selected grid", 46, INK, True)
    label(54, 162, "45° pitch    /    Zero yaw and roll    /    55° reference field of view    /    Grid position (32, 32)", 23, SECONDARY)
    box(44, 218, 688, 592, "white")
    box(754, 218, 742, 592, "white")
    label(72, 244, "Grid seen from above", 28, INK, True)
    label(72, 292, "The orange cell is missing from both sweeps.", 20, SECONDARY)
    for i in range(-5, 5):
        for j in range(-1, 6):
            key = 64*(32+j)+32+i
            fill = "#cde9e4" if key in both else "#eef3f6"
            if key == cell:
                fill = "#ffcba8"
            box(388+60*i, 635-60*j, 58, 58, fill)
    for poly, color in ((base, TEAL), (goal, blue)):
        line = [xy(388+60*i, 695-60*j) for i, j in poly]
        draw.line(line+line[:1], fill=color, width=3*k, joint="curve")
    dot(388, 695, INK)
    label(388, 717, "Camera", 16, INK, True, "mt")
    dot(388+60*x, 695-60*z, ORANGE)
    label(598, 597, "35,33", 15, ORANGE, True, "mt")
    label(92, 774, "4:3 outline", 18, TEAL, True)
    label(242, 774, "16:9 outline", 18, blue, True)
    box(423, 773, 17, 17, "#cde9e4")
    label(450, 774, "Selected cells", 18, SECONDARY, True)

    label(784, 244, "The same point on screen", 28, INK, True)
    label(784, 292, "The point projects just inside the upper right corner.", 20, SECONDARY)
    box(805, 335, 640, 360, "#e3effe", blue)
    box(885, 335, 480, 360, "#e7f7f3", TEAL)
    label(1125, 483, "Original 4:3 area", 24, TEAL, True, "mt")
    label(1125, 529, "Same vertical framing", 20, SECONDARY, False, "mt")
    px, py = 1125+320*u, 515-180*v
    draw.line([xy(px, py), xy(1386, 401), xy(1298, 401)], fill=ORANGE, width=2*k)
    label(1290, 391, "Test point", 19, ORANGE, True, "rt")
    dot(px, py, ORANGE)
    label(805, 720, "Offset from camera in grid cells    (+3.01, +4.30, +1.99)", 19, INK, True)
    label(805, 766, "The model allows geometry at any height.", 19, SECONDARY)
    label(53, 850, "Within one cell of camera height, this gap disappears. No in-game terrain loss has been established.", 22, SECONDARY)
    return canvas.resize((1540, 916), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    image = chart(*read_scene(args.image, args.dump))
    destination = HERE.parents[1] / "Docs/graphics/samples/hunt-pitch.png"
    with destination.open("xb") as output:
        image.save(output, "PNG")
    print(destination)
