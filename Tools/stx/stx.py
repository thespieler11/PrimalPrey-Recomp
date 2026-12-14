"""STEX v1 <-> editable PNG mip bundles. Only creates new outputs."""
import argparse
from collections import Counter
from dataclasses import dataclass, field
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
from struct import Struct

import numpy as np
from PIL import Image


@dataclass
class Layout:
    fmt: str
    header: bytes
    mips: list
    tags: dict
    regions: int
    size: int
    region_points: tuple
    material_tags: dict = field(default_factory=dict)


def parse(blob, *, header_only=False):
    pos = 0

    def take(n):
        nonlocal pos
        pos += n
        if pos > len(blob):
            raise ValueError("truncated STEX metadata")
        return blob[pos-n:pos]

    def read(fmt):
        spec = Struct("<" + fmt)
        return spec.unpack(take(spec.size))

    def string():
        return take(read("H")[0])

    def pairs(n):
        return {string(): string() for _ in range(n)}

    magic, version, w, h, count, nt, nr, again = read("4sI8xIII4xII4s")
    if (magic, version, again) != (b"STEX", 1, b"STEX"):
        raise ValueError("expected STEX v1")
    if not (0 < w <= 4096 and 0 < h <= 4096 and 0 < count <= 16):
        raise ValueError("dimensions or mip count out of range")
    material_tags = pairs(nt)
    region_points = []
    for _ in range(nr):
        points, tags = read("2xHH")
        region_points.append(tuple(Struct("<2f").iter_unpack(take(8 * points))))
        pairs(tags)
    fmt = string().decode("ascii")
    if fmt not in ("555", "5551", "888", "8888") or read("II") != (w, h):
        raise ValueError("unexpected format or descriptor")
    take(1104)
    tags = pairs(read("H")[0])
    stride = 2 if fmt.startswith("5") else 3
    end = pos + count * 36
    mips = []
    for i in range(count):
        x, y, pitch, color, alpha = read("III16xII")
        if (x, y) != (max(1, w >> i), max(1, h >> i)) or pitch != x * stride or color != end:
            raise ValueError(f"bad color layout at mip {i}")
        end += y * pitch
        if alpha != (end if len(fmt) == 4 else 0xffffffff):
            raise ValueError(f"bad alpha offset at mip {i}")
        if len(fmt) == 4:
            end += x * y
        mips.append((x, y, color, alpha))
    if len(blob) != (pos if header_only else end):
        raise ValueError("unexpected file length")
    return Layout(fmt, blob[:pos], mips, tags, nr, end, tuple(region_points), material_tags)


def pixels(blob, layout, index):
    """Raw channel conversion. No premultiplication, alpha cutoff or mip generation."""
    w, h, offset, alpha = layout.mips[index]
    packed = layout.fmt.startswith("5")
    extra = None
    if packed:
        words = np.frombuffer(blob, "<u2", w*h, offset).reshape(h, w)
        rgb = np.stack([((words >> shift) & 31) * 255 // 31 for shift in (10, 5, 0)], axis=2)
        extra = np.packbits(words >> 15).tobytes()
    else:
        rgb = np.frombuffer(blob, "u1", 3*w*h, offset).reshape(h, w, 3)[:, :, ::-1]
    if len(layout.fmt) == 4:
        mask = np.frombuffer(blob, "u1", w*h, alpha).reshape(h, w, 1)
        rgb = np.concatenate((rgb, mask), axis=2)
    return Image.fromarray(rgb.astype("u1")), extra


def preview(path, checked=lambda p: p):
    """Resolve only explicit external siblings for review. Never use previews for packing."""
    data = checked(path).read_bytes()
    layout = parse(data)
    if layout.tags.get(b"Externalized") != b"Yes":
        return pixels(data, layout, 0)[0]

    def sibling(key, mode):
        leaf = layout.tags[key].decode("ascii")
        if Path(leaf).name != leaf or Path(leaf).suffix.lower() != ".jpg":
            raise ValueError("expected a sibling JPEG")
        file = path.with_name(leaf)
        if file.resolve().parent != path.resolve().parent:
            raise ValueError("external image outside texture folder")
        with Image.open(checked(file), formats=["JPEG"]) as image:
            return image.convert(mode)

    src = sibling(b"ExternRGBMIP-0", "RGB")
    if len(layout.fmt) == 4:
        alpha = sibling(b"ExternAlphaMIP-0", "L")
        if alpha.size != src.size:
            raise ValueError("external mask dimensions differ")
        src.putalpha(alpha)
    return src


def unpack(blob):
    layout = parse(blob)
    files = {"header.bin": layout.header}
    for i in range(len(layout.mips)):
        image, extra = pixels(blob, layout, i)
        png = BytesIO()
        image.save(png, format="PNG")
        files[f"mip-{i}.png"] = png.getvalue()
        if extra is not None:
            files[f"bit15-{i}.bin"] = extra
    return files


def pack(get):
    layout = parse(get("header.bin"), header_only=True)
    out = bytearray(layout.header)
    for i, (w, h, _, _) in enumerate(layout.mips):
        with Image.open(BytesIO(get(f"mip-{i}.png")), formats=["PNG"]) as image:
            if image.size != (w, h) or image.mode != ("RGBA" if len(layout.fmt) == 4 else "RGB"):
                raise ValueError(f"preserve dimensions and RGB(A) mode at mip {i}")
            arr = np.asarray(image)
        if layout.fmt.startswith("5"):
            bits = get(f"bit15-{i}.bin")
            if len(bits) != (w*h + 7)//8:
                raise ValueError("bad spare-bit plane")
            top = np.unpackbits(np.frombuffer(bits, "u1"), count=w*h).reshape(h, w).astype("<u2")
            r, g, b = ((arr[:, :, :3].astype("<u2") * 31 + 127) // 255).transpose(2, 0, 1)
            out.extend(((top << 15) | (r << 10) | (g << 5) | b).astype("<u2").tobytes())
        else:
            out.extend(arr[:, :, 2::-1].tobytes())
        if len(layout.fmt) == 4:
            out.extend(arr[:, :, 3].tobytes())
    if len(out) != layout.size:
        raise ValueError("rebuilt payload length mismatch")
    return bytes(out)


def audit(home, manifest):
    expected = json.loads(manifest.read_text(encoding="utf-8-sig"))
    paths = {p.relative_to(home.parent).as_posix(): p for p in home.rglob("*")
             if p.is_file() and p.suffix.lower() == ".stx"}
    if len(paths) != 307 or set(paths) != {k for k in expected if k.lower().endswith(".stx")}:
        raise ValueError("corpus differs from the 307-file manifest")
    formats, external, sizes = Counter(), Counter(), Counter()
    total = levels = regions = colors = masks = 0

    def checked(path):
        key = path.relative_to(home.parent).as_posix().lower()
        if sha256(path.read_bytes()).hexdigest().upper() != lower[key].upper():
            raise ValueError(f"manifest mismatch: {key}")
        return path

    lower = {name.lower(): digest for name, digest in expected.items()}
    for key, path in sorted(paths.items()):
        blob = path.read_bytes()
        if sha256(blob).hexdigest().upper() != expected[key].upper():
            raise ValueError(f"manifest mismatch: {key}")
        layout = parse(blob)
        files = unpack(blob)
        if pack(files.__getitem__) != blob:
            raise ValueError(f"round trip mismatch: {key}")
        formats[layout.fmt] += 1
        external[layout.tags.get(b"Externalized", b"absent")] += 1
        if layout.tags.get(b"Externalized") == b"Yes":
            image = preview(path, checked)
            colors += 1
            masks += image.mode == "RGBA"
        sizes[layout.mips[0][:2]] += 1
        total += len(blob)
        levels += len(layout.mips)
        regions += bool(layout.regions)
    print(f"{len(paths)} byte-exact files, {total} bytes, {levels} PNG levels, {regions} with regions")
    print("format", dict(formats), "Externalized", dict(external), "sizes", dict(sizes))
    print("Hash-checked external preview references", colors, "color,", masks, "alpha")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    sub = cli.add_subparsers(dest="action", required=True)
    for action, src, dest in [("preview", "STX", "NEW_PNG"), ("unpack", "STX", "NEW_BUNDLE"),
                              ("pack", "BUNDLE", "NEW_STX"),
                              ("audit", "HOME", "MANIFEST")]:
        cmd = sub.add_parser(action)
        cmd.add_argument("source", type=Path, metavar=src)
        cmd.add_argument("target", type=Path, metavar=dest)
    args = cli.parse_args()
    src, dest = args.source, args.target
    if args.action == "audit":
        audit(src, dest)
    elif args.action == "preview":
        image = preview(src)
        with dest.open("xb") as f:
            image.save(f, format="PNG")
    elif args.action == "unpack":
        files = unpack(src.read_bytes())
        dest.mkdir()
        for name, data in files.items():
            with (dest / name).open("xb") as f:
                f.write(data)
    else:
        data = pack(lambda name: (src / name).read_bytes())
        with dest.open("xb") as f:
            f.write(data)


if __name__ == "__main__":
    main()
