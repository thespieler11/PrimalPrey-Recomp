"""Private eight-sample experiment. No game writes, GPU run requires an explicit command."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import numpy as np
from PIL import Image
import stx

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"
VENDOR = OUT / "vendor/waifu2x-ncnn-vulkan-20250915-windows"
MODEL = "models-upconv_7_photo"
PINS = {
    "waifu2x-ncnn-vulkan.exe": "7EF2EFC4C54E1A963046B3A9B0AEE6BCA5B1487A7C907373035A10F4187A733D",
    "vcomp140.dll": "55ABA23CDCD6484FBB06F4155B8CA75ADFCE7A881F10AFD0C49457165E677164",
    MODEL + "/scale2.0x_model.bin": "25A2BB25B29E43E63179AAC216CD87690791243A436328506D4EF9FCA88EE962",
    MODEL + "/scale2.0x_model.param": "66DA0DB6342450B9C9C5DD1A05D20245BEC4DCA7878B8B57CA7BCFC5BE1807C9",
}
SAMPLES = [
    ("Wall panels", "wall_sides", True),
    ("Cracked mud", "cracked_mud2", True),
    ("Forest floor", "forest2", True),
    ("Cycad", "cycad", False),
    ("Araucaria", "araucaria", False),
    ("Compass", "hud_compass", False),
    ("Health icon", "hud_icon_health", False),
    ("T. rex", "trex_m_head", False),
]
PAD = 16


def prepare(run, home, manifest):
    hashes = {k.lower(): v for k, v in json.loads(manifest.read_text(encoding="utf8")).items()}

    def checked(path):
        key = path.relative_to(home.parent).as_posix().lower()
        if sha256(path.read_bytes()).hexdigest().upper() != hashes[key].upper():
            raise ValueError(f"manifest drift at {key}")
        return path

    run.mkdir()
    (run / "input").mkdir()
    (run / "source").mkdir()
    for _, name, wrap in SAMPLES:
        path, = home.rglob(name + ".stx")
        data = checked(path).read_bytes()
        layout = stx.parse(data)
        if layout.tags.get(b"Externalized") == b"Yes":
            def read_tag(key, mode):
                leaf = layout.tags[key].decode("ascii")
                if Path(leaf).name != leaf:
                    raise ValueError("expected local sibling")
                with Image.open(checked(path.with_name(leaf))) as image:
                    return image.convert(mode)
            src = read_tag(b"ExternRGBMIP-0", "RGB")
            src.putalpha(read_tag(b"ExternAlphaMIP-0", "L"))
            origin = "external JPEG pair"
        else:
            src, _ = stx.pixels(data, layout, 0)
            origin = "embedded"
        print(name, src.size, origin, src.getextrema())
        src.save(run / "source" / (name + ".png"))
        color = np.asarray(src.convert("RGB"))
        pad = np.pad(color, ((PAD, PAD), (PAD, PAD), (0, 0)), mode="wrap" if wrap else "reflect")
        Image.fromarray(pad).save(run / "input" / (name + ".png"))


def gpu(run):
    for key, pin in PINS.items():
        if sha256((VENDOR / key).read_bytes()).hexdigest().upper() != pin:
            raise ValueError(f"unexpected tool or weight bytes: {key}")
    if sorted(p.name for p in (run / "input").iterdir()) != sorted(n + ".png" for _, n, _ in SAMPLES):
        raise ValueError("expected exactly the eight pilot images")
    for folder in ("raw", "after"):
        if (run / folder).exists():
            raise FileExistsError(run / folder)
    gate = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                           r"C:\Users\clint\codex-mgr\unity-lock.ps1", "-Action", "check",
                           "-Lane", "graphics"], capture_output=True, text=True)
    print(gate.stdout.strip(), flush=True)
    if gate.returncode or gate.stdout.strip() != "NOT_GAMING":
        raise SystemExit("GPU job deferred")
    (run / "raw").mkdir()
    subprocess.run([str(VENDOR / "waifu2x-ncnn-vulkan.exe"), "-i", str(run / "input"),
                    "-o", str(run / "raw"), "-m", MODEL, "-n", "-1", "-s", "2", "-g", "0",
                    "-j", "1:1:1", "-t", "384", "-f", "png", "-v"], cwd=VENDOR, check=True)
    (run / "after").mkdir()
    for _, name, _ in SAMPLES:
        file = name + ".png"
        with Image.open(run / "source" / file) as src, Image.open(run / "raw" / file) as raw:
            w, h = src.size
            d = PAD*2
            if raw.size != ((w + d)*2, (h + d)*2):
                raise ValueError(f"bad 2x dimensions for {name}")
            color = raw.crop((d, d, d + 2*w, d + 2*h)).convert("RGB")
            if src.mode == "RGBA":
                color.putalpha(src.getchannel("A").resize(color.size, Image.Resampling.NEAREST))
            color.save(run / "after" / file)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["prepare", "gpu"])
    parser.add_argument("name")
    parser.add_argument("--root", type=Path, default=Path(r"H:\Primal Prey Recomp"))
    args = parser.parse_args()
    if not args.name.isalnum():
        parser.error("choose a fresh alphanumeric scratch ID")
    run = OUT / args.name
    if args.action == "prepare":
        prepare(run, args.root / "Primal Prey/Home", args.root / "Lab/manifest.json")
    else:
        gpu(run)


if __name__ == "__main__":
    main()
