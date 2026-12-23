"""Render a matched diagnostic of the sampled cell sets, without any installed art."""
import argparse
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

from hunt_sampling import Direction, sample_grid
from hunt_view import View, retain_and_extend
from plot_hunt_view import HERE, INK, TEAL, SECONDARY


def chart(direction):
    origin = 32.25, 32.75
    params = 40, (64, 64), origin, 0
    reference = sample_grid(direction, 55, *params)
    wide = sample_grid(direction, 2*View(55, 16/9).half_angle, *params)
    union = retain_and_extend(reference, wide, 4096)
    src, changed = set(reference), set(wide)
    lost, added = src-changed, changed-src
    canvas = Image.new("RGB", (1520, 822), "#f6f9fa")
    draw = ImageDraw.Draw(canvas)
    red, blue = "#bf4015", "#2473b6"

    def text(x, y, msg, pt, bold=False, color=INK):
        font = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        draw.text((x, y), msg, font=ImageFont.truetype(str(font), pt), anchor="lt", fill=color)

    text(51, 42, "PRIMAL PREY    /    OFFLINE DIAGNOSTIC     •     ONE SYNTHETIC VIEW", 18, True, TEAL)
    text(51, 87, f"Widening to 16:9 drops {len(lost)} reference cells in this model", 44, True)
    text(51, 158, "The same camera position and heading, using three selection rules on a 64 × 64 grid.", 24, color=SECONDARY)
    panels = [(src, "Original 4:3", f"{len(src)} selected cells"),
              (changed, "Wider angle alone", f"{len(changed)} selected   /   {len(lost)} dropped"),
              (set(union), "Preserve and extend", f"{len(union)} selected   /   all originals kept")]
    for i, (cells, title, count) in enumerate(panels):
        x = 45 + i*480
        draw.rectangle((x, 215, x+465, 657), fill="white")
        text(x+20, 242, title, 27, True)
        text(x+20, 286, count, 19, color=SECONDARY)
        for row in range(29, 54):
            for col in range(14, 51):
                key = row*64+col
                l, t = x+12+(col-14)*12, 329+(53-row)*12
                color = "#edf2f4"
                if key in cells:
                    color = TEAL if key in src else blue
                elif key in src:
                    color = red
                draw.rectangle((l, t, l+10, t+10), fill=color)
                if key in lost and i:
                    draw.rectangle((l-1, t-1, l+11, t+11), outline=red if i==1 else INK, width=2)
                    draw.rectangle((l+4, t+4, l+6, t+6), fill="white")
        cx, cy = x+12+(origin[0]-14)*12, 329+(54-origin[1])*12
        draw.ellipse((cx-7, cy-7, cx+7, cy+7), fill=INK, outline="white", width=2)
    for x, color, desc in [(53, TEAL, "Reference cells"), (315, blue, f"{len(added)} additional cells"),
                           (634, red, "Dropped cells"), (923, INK, "Outlined cells are retained on the right")]:
        draw.rectangle((x, 698, x+16, 714), fill=color)
        text(x+29, 697, desc, 19, True)
    text(53, 759, "Grid selection only. The dot marks the camera. This does not establish that terrain is missing in the game.", 20, color=SECONDARY)
    return canvas


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    image = chart(Direction(args.dump))
    destination = HERE.parents[1] / "Docs/graphics/samples/hunt-cells.png"
    with destination.open("xb") as f:
        image.save(f, "PNG")
    print(destination)
