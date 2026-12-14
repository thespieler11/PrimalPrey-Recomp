"""Generate a local numeric diagnostic. Uses no game art or captured frames."""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont
from plot_hunt_view import HERE, INK, SECONDARY, TEAL, ORANGE
from shadow_light import interval, light


def clock(minute):
    return f"{minute//60:02}:{minute%60:02}"


def chart():
    scale = 2
    canvas = Image.new("RGB", (1500*scale, 910*scale), "#f4f8fa")
    draw = ImageDraw.Draw(canvas)

    def xy(x, y):
        return round(x*scale), round(y*scale)

    def text(x, y, label, size=20, bold=False, color=INK, anchor="lt"):
        path = Path("C:/Windows/Fonts") / ("segoeuib.ttf" if bold else "segoeui.ttf")
        font = ImageFont.truetype(str(path), size*scale)
        draw.text(xy(x, y), label, font=font, fill=color, anchor=anchor)

    def x(m):
        return 160+1250*m/1440

    intervals = [interval(day) for day in range(1, 366)]
    start, end = max(a for a, _ in intervals), min(b for _, b in intervals)
    span = f"{clock(start)} – {clock(end)}"
    text(58, 38, "PRIMAL PREY     /     OFFLINE LIGHTING DIAGNOSTIC     /     G1 AND Q2", 18, True, TEAL)
    text(56, 82, "Match scene time before judging shadow edges", 45, True)
    text(58, 155, "The weather model gives the same fill byte of 191 during the shaded hours on all 365 days.",
         25, color=SECONDARY)
    for index, day in enumerate((180, 365)):
        top = 215+index*295
        def y(value):
            return top+218-140*value/255
        draw.rectangle((xy(56, top), xy(1444, top+277)), fill="white")
        text(84, top+22, f"Day {day}", 23, True)
        first, last = interval(day)
        text(230, top+24, f"Constant at 191 from {clock(first)} to {clock(last)}", 20, color=SECONDARY)
        draw.rectangle((xy(x(start), y(255)), xy(x(end+1), y(0))), fill="#d9f2ed")
        for val in (0, 128, 191, 255):
            draw.line((xy(x(0), y(val)), xy(x(1440), y(val))), fill="#d3dee3", width=2)
            text(139, y(val), str(val), 17, color=SECONDARY, anchor="rm")
        for h in range(0, 25, 3):
            text(x(h*60), top+244, f"{h:02}:00", 17, color=SECONDARY, anchor="mm")
        data = [light(day, m).fill for m in range(1440)]
        points = [xy(x(m), y(value)) for m, value in enumerate(data)]
        draw.line(points, fill=TEAL, width=4*scale, joint="curve")
        for m in (first, last+1):
            draw.line([points[m-1], points[m]], fill=ORANGE, width=5*scale)
            for k in (m-1, m):
                draw.ellipse((xy(x(k)-5, y(data[k])-5), xy(x(k)+5, y(data[k])+5)), fill=ORANGE)
        text(x((start+end)/2), y(78), span, 23, True, TEAL, "mm")
        text(1410, top+26, "Fill byte by in-game time", 18, color=SECONDARY, anchor="rt")
    text(58, 825, "Orange marks the one-minute transitions. The curves show raster input before row weighting and blending.",
         21, True)
    text(58, 863, "Synthetic clock sweep only. Visible brightness, weather overrides and refresh timing remain unverified.",
         20, color=SECONDARY)
    return canvas.resize((1500, 910), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    destination = HERE.parents[1] / "Docs/graphics/samples/shadow-light.png"
    image = chart()
    with destination.open("xb") as f:
        image.save(f, "PNG")
    print(destination)
