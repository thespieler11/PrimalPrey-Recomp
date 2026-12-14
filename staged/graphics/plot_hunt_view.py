"""Bright diagnostic chart of the offline model. No game or game assets required."""
from math import radians, sin, cos
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont
from hunt_view import View

HERE = Path(__file__).resolve().parent
INK, SECONDARY, TEAL, ORANGE = "#112e3c", "#475d68", "#006a66", "#af420e"


def chart():
    scale = 2
    canvas = Image.new("RGB", (1440*scale, 950*scale), "#f6f9fa")
    draw = ImageDraw.Draw(canvas)

    def xy(x, y):
        return round(scale*x), round(scale*y)

    def label(x, y, text, size=20, color=INK, bold=False, anchor="lt"):
        path = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        draw.text(xy(x, y), text, font=ImageFont.truetype(str(path), size*scale),
                  fill=color, anchor=anchor)

    def line(a, b, color, w=2):
        draw.line((xy(*a), xy(*b)), fill=color, width=w*scale)

    def dot(x, y, radius, color):
        draw.ellipse((xy(x-radius, y-radius), xy(x+radius, y+radius)), fill=color)

    label(58, 40, "PRIMAL PREY    /    GRAPHICS DIAGNOSTIC     •     OFFLINE MODEL", 18, TEAL, True)
    label(58, 86, "Ultrawide reaches past the original grid samples", 46, bold=True)
    label(58, 164, "At a 55° reference angle, each outer sample is 41.5° from center. A 3440 × 1440 view reaches 43.0°.", 24)
    draw.rectangle((xy(48, 225), xy(1392, 812)), fill="white")
    label(78, 258, "Grid footprint from above", 26, bold=True)
    label(78, 304, "3440 × 1440    /    example span of 40 cells", 18, SECONDARY)
    view = View(55, 3440/1440)
    cx, cy, step = 387, 683, 14.9

    def plane(p):
        x, z = p
        return (cx+x*step, cy-z*step)

    for extra, fill in [(True, "#ffe3bb"), (False, "#b5e6df")]:
        points = [plane(p) for p in view.polygon(40, extra)]
        draw.polygon([xy(*p) for p in points], fill=fill)
    for i in range(-19, 20):
        line(plane((i, -2)), plane((i, 21)), "#edf3f3", 1)
    for i in range(-2, 22):
        line(plane((-19, i)), plane((19, i)), "#edf3f3", 1)
    for extra, color in [(True, ORANGE), (False, TEAL)]:
        points = [plane(p) for p in view.polygon(40, extra)]
        for a, b in zip(points, points[1:] + points[:1]):
            line(a, b, color)
        for p in points[1:]:
            dot(*p, 5, color)
    for sign in (-1, 1):
        angle = radians(view.half_angle*sign)
        line((cx, cy), plane((24*sin(angle), 24*cos(angle))), INK, 3)
    dot(cx, cy, 7, INK)
    label(cx, cy+41, "Camera", 16, INK, True, "mt")
    for x, color, text in [(84, TEAL, "Original"), (247, ORANGE, "Proposed extension"), (528, INK, "View edges")]:
        line((x, 775), (x+23, 775), color, 4)
        label(x+32, 765, text, 17, color, True)
    line((728, 263), (728, 775), "#dee7eb", 1)

    label(766, 258, "Remaining angle per side", 26, bold=True)
    label(766, 304, "Original outer sample minus proposed half-angle", 18, SECONDARY)
    origin, unit = 1138, 9.6
    for tick in [-15, 0, 15]:
        x = origin + tick*unit
        line((x, 364), (x, 708), "#9db1b8" if not tick else "#d7e2e6", 1)
        label(x, 343, f"{tick}°", 16, SECONDARY, anchor="mt")
    for i, (w, h) in enumerate([(1152,864), (1920,1200), (1920,1080), (2560,1080), (3440,1440), (5120,1440)]):
        sample = View(55, w/h)
        delta = sample.outer-sample.half_angle
        color = TEAL if delta >= 0 else ORANGE
        y = 390+i*58
        label(766, y-10, f"{w} × {h}", 19, bold=w == 3440)
        line((origin, y), (origin+delta*unit, y), color, 22)
        label(1357, y-10, f"{delta:+.2f}°", 19, color, True, "rt")
    label(766, 746, "Negative values flag a coverage risk.", 19, ORANGE, True)
    label(766, 778, "Positive values alone cannot establish visibility.", 18, SECONDARY)
    label(58, 854, "The proposed extension retains the original points and adds lateral samples to restore a 14° margin.", 21, INK, True)
    label(58, 897, "This diagram models continuous angles. It does not measure rendered coverage, missing terrain or frame rate.", 19, SECONDARY)
    return canvas.resize((1440, 950), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    destination = HERE.parents[1] / "Docs/graphics/samples/hunt-grid.png"
    with destination.open("xb") as f:
        chart().save(f, "PNG")
    print(destination)
