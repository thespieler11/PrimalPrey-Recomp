"""Read STEX v1 metadata and check mip ranges without decoding or writing art."""
import argparse
from collections import Counter
from pathlib import Path
import struct


def inspect(path):
    size = path.stat().st_size
    with path.open("rb") as stream:
        def read(fmt):
            layout = struct.Struct("<" + fmt)
            return layout.unpack(stream.read(layout.size))

        def skip_strings(count):
            for _ in range(count):
                stream.seek(read("H")[0], 1)

        magic, version, w, h, levels, tags, regions, again = read("4sI8xIII4xII4s")
        if (magic, version, again) != (b"STEX", 1, b"STEX"):
            raise ValueError("signature/version")
        if not (0 < w <= 4096 and 0 < h <= 4096 and 0 < levels <= 16):
            raise ValueError("bounds")
        skip_strings(2 * tags)
        for _ in range(regions):
            points, pairs = read("2xHH")
            stream.seek(8 * points, 1)
            skip_strings(2 * pairs)
        fmt = stream.read(read("H")[0]).decode("ascii")
        if fmt not in ("555", "5551", "888", "8888") or read("II") != (w, h):
            raise ValueError("format or descriptor")
        stream.seek(1104, 1)
        skip_strings(2 * read("H")[0])
        stride = 2 if fmt.startswith("5") else 3
        cursor = stream.tell() + levels * 36
        for i in range(levels):
            mw, mh, pitch, rgb, alpha = read("III16xII")
            if (mw, mh) != (max(1, w >> i), max(1, h >> i)) or pitch != mw * stride:
                raise ValueError(f"mip {i} dimensions or pitch")
            if rgb != cursor:
                raise ValueError(f"mip {i} color offset")
            cursor += pitch * mh
            if len(fmt) == 4:
                if alpha != cursor:
                    raise ValueError(f"mip {i} alpha offset")
                cursor += mw * mh
            elif alpha != 0xFFFFFFFF:
                raise ValueError(f"mip {i} alpha sentinel")
        if cursor != size:
            raise ValueError("final payload boundary")
        return fmt, w, h, levels, regions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("home", type=Path)
    root = parser.parse_args().home
    paths = sorted(p for p in root.rglob("*") if p.suffix.lower() == ".stx" and p.is_file())
    results = []
    for path in paths:
        try:
            results.append(inspect(path))
        except (ValueError, OSError, struct.error) as exc:
            print(path.relative_to(root), exc)
    print("STX files", len(paths), "validated layouts", len(results))
    print("Formats", dict(sorted(Counter(row[0] for row in results).items())))
    print("Levels", dict(sorted(Counter(row[3] for row in results).items())))
    print("Files with regions", sum(row[4] > 0 for row in results))
    if not paths or len(results) != len(paths):
        raise SystemExit("Incomplete inventory. Inspect exceptions before planning conversions.")


if __name__ == "__main__":
    main()
