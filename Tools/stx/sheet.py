"""Make a local, ungraded contact sheet and measure same-size reconstruction error."""
import argparse
from hashlib import sha256
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from pilot import HERE, OUT, SAMPLES

# Source-pixel origins for a 128 px crop. Show the entire 64 px icon.
ORIGINS = [(0, 128), (78, 62), (40, 65), (64, 0), (0, 0), (64, 0), (0, 0), (128, 128)]
R = Image.Resampling


def metrics(source, after):
    raw = np.array(source.convert("RGB"), dtype=float)
    weight = np.asarray(source.convert("RGBA").getchannel("A"), dtype=float) / 255
    if source.mode == "RGBA":
        expected = source.getchannel("A").resize(after.size, R.NEAREST)
        if expected.tobytes() != after.getchannel("A").tobytes():
            raise ValueError("alpha drift")
    for variant in (after.convert("RGB"), source.convert("RGB").resize(after.size, R.LANCZOS)):
        back = np.asarray(variant.resize(source.size, R.BOX), dtype=float)
        yield float(np.average(np.abs(raw-back).mean(axis=2), weights=weight))


def build(run, target):
    sheet = Image.new("RGB", (1224, 1656), "#fafaf7")
    draw = ImageDraw.Draw(sheet)
    ink, accent, muted = "#172d36", "#00695c", "#475e68"

    def label(x, y, text, size, bold=False, fill=ink):
        face = "segoeuib.ttf" if bold else "segoeui.ttf"
        font = ImageFont.truetype(str(Path(r"C:\Windows\Fonts") / face), size)
        draw.text((x, y), text, font=font, fill=fill, anchor="lt")

    label(44, 36, "PRIMAL PREY     /     TEXTURE STUDY                                      01     /     PRIVATE COMPARISON", 17, True, accent)
    label(44, 76, "Original textures and waifu2x", 44, True)
    label(44, 144, "Matched crops at equal scale. Original pixels on the left, 2× photo model on the right. Denoising off.", 21, fill=muted)
    for col in range(2):
        x = 44 + col*608
        label(x, 207, "ORIGINAL   /   NEAREST", 16, True, muted)
        label(x+272, 207, "WAIFU2X   /   2×", 16, True, accent)
    for i, ((title, name, _), (left, top)) in enumerate(zip(SAMPLES, ORIGINS, strict=True)):
        filename = name + ".png"
        src = Image.open(run / "source" / filename)
        out = Image.open(run / "after" / filename)
        if out.size != tuple(v * 2 for v in src.size) or src.mode != out.mode:
            raise ValueError(f"shape mismatch for {name}")
        print(name, *(f"{v:.3f}" for v in metrics(src, out)), sha256((run/"after"/filename).read_bytes()).hexdigest()[:16])
        x, y = 44 + i%2*608, 244 + i//2*334
        draw.line((x, y, x+528, y), "#c1ceca", 1)
        label(x, y+16, f"{i+1:02}", 20, True, accent)
        label(x+40, y+14, title, 23, True)
        origin = "JPEG pair" if name in ("cycad", "araucaria") else "STX"
        label(x+354, y+18, f"{origin}    {src.width} × {src.height}", 16, fill=muted)
        side = min(128, src.width)
        for j, im in enumerate((src, out)):
            box = tuple(a*(1+j) for a in (left, top, left+side, top+side))
            crop = im.crop(box).convert("RGBA").resize((256, 256), R.NEAREST)
            matte = Image.new("RGB", crop.size, "#344952" if name == "hud_compass" else "#e2e9ea")
            matte.paste(crop, mask=crop.getchannel("A"))
            sheet.paste(matte, (x+j*272, y+54))
    label(44, 1594, "128 px source crops. The 64 px icon is shown whole. Original alpha enlarged by nearest neighbor. No color grading.", 19, fill=muted)
    with target.open("xb") as file:
        sheet.save(file, "PNG")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name")
    args = parser.parse_args()
    if not args.name.isalnum():
        parser.error("invalid scratch ID")
    build(OUT / args.name, HERE.parents[1] / "Docs/graphics/samples" / (args.name + ".png"))
