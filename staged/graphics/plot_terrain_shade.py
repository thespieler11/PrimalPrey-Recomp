"""A flat-plane numerical diagnostic with one synthetic source. No game data."""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

from hunt_mesh import Mesh
from plot_hunt_view import HERE, INK, SECONDARY, TEAL, ORANGE
from terrain_shade import Source, level, reference, segment_square, shade, squared


def panels():
    mesh = Mesh((8, 8), 64., (), (), ())
    start, end = (200., 0., 200.), (320., 0., 320.)
    cells = {27: (Source(27, start, end, 120.),)}
    data = [[], [], []]
    for z in range(60, 460):
        for x in range(60, 460):
            p = (x, 0., z)
            data[0].append(level(((120., reference(squared(p, start))),)))
            data[1].append(level(((120., reference(segment_square(p, start, end))),)))
            data[2].append(shade(mesh, p, cells, (reference, reference)))
    return data


def chart():
    canvas = Image.new("RGB", (3000, 1740), "#f4f8fa")
    draw = ImageDraw.Draw(canvas)

    def label(x, y, text, size=20, color=INK, bold=False, anchor="lt"):
        path = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        font = ImageFont.truetype(str(path), size*2)
        draw.text((2*x, 2*y), text, font=font, fill=color, anchor=anchor)

    def color(byte):
        return tuple(round(a+(b-a)*(255-byte)/80)
                     for a, b in zip((237, 245, 247), (0, 101, 99)))

    label(56, 37, "PRIMAL PREY     /     OFFLINE TERRAIN DIAGNOSTIC", 18, TEAL, True)
    label(54, 77, "Which vertices can a placement shade?", 46, bold=True)
    label(56, 148, "A synthetic source on flat terrain. The cell search and distance test limit the reach of the segment.",
          23, SECONDARY)
    for i, (title, data) in enumerate(zip(("Radial distance only", "Segment only", "Both gates, then segment"),
                                           panels(), strict=True)):
        left = 56+473*i
        draw.rectangle((2*left, 420, 2*(left+442), 1450), fill="white")
        label(left+21, 230, title, 24, INK, True)
        tile = Image.new("RGB", (400, 400))
        tile.putdata(list(map(color, data)))
        x, y = left+21, 276
        canvas.paste(tile.resize((800, 800), Image.Resampling.NEAREST), (2*x, 2*y))
        if i:
            draw.line((2*(x+140), 2*(y+140), 2*(x+260), 2*(y+260)), fill=ORANGE, width=4)
            draw.ellipse((2*(x+255), 2*(y+255), 2*(x+265), 2*(y+265)), fill=ORANGE)
        draw.ellipse((2*(x+133), 2*(y+133), 2*(x+147), 2*(y+147)), fill=ORANGE, outline="white", width=3)
        label(left+21, 691, f"{sum(v < 255 for v in data):,} affected probes", 18, SECONDARY, True)
    label(56, 756, "Vertex record byte", 19, INK, True)
    for u in range(241):
        draw.line((510+2*u, 1517, 510+2*u, 1544), fill=color(255-u/3), width=2)
    label(255, 786, "255   unchanged", 16, SECONDARY)
    label(495, 786, "175", 16, SECONDARY, anchor="rt")
    label(560, 755, "Orange marks the source and its diagonal segment. Teal indicates more shading.", 21, ORANGE, True)
    label(560, 797, "400 × 400 probes per panel, cell size 64, radius 120. Square-root control.", 20, SECONDARY)
    return canvas.resize((1500, 870), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    path = HERE.parents[1] / "Docs/graphics/samples/terrain-shade.png"
    result = chart()
    with path.open("xb") as f:
        result.save(f, "PNG")
    print(path)
