"""Read-only shadow settings trace and held Q2 comparison. No file output."""
import argparse
from configparser import ConfigParser
from pathlib import Path
import re
from struct import unpack_from

from hunt_shadows import check_shadow_path
from hunt_setup import setup_span, far_values
from hunt_view import verify_image
from profiles import HERE, IDS, INPUTS, digest, render
from projection import BASE

# Name pointer, SGraphicsData offset, setup offset, parser offset in copy order.
FIELDS = (
    ("gfx_shadowstatics", 0x600050, 0x9c, 0x70, 0x4284),
    ("gfx_shadowactors", 0x60004c, 0x98, 0x74, 0x4288),
    ("gfx_shadowtree", 0x600048, 0xa0, 0x78, 0x428c),
    ("gfx_shadowquality", 0x600054, 0xa4, 0x68, 0x427c),
)
Q2_HASH = "4AA20E75CCAD749672F5B96C4EAEC93FF1CABE0595E4FA2293EB1FAD1FE89055"
RENDERERS = ("CTexRen", "CTex2XAARen", "CTex4XAARen")


def audit(data):
    tiers = check_shadow_path(data)

    def read(site, fmt="I"):
        return unpack_from("<"+fmt, data, site-BASE)[0]

    def expect(site, value, fmt="I"):
        if read(site, fmt) != value:
            raise ValueError(f"shadow setting trace mismatch at {site:X}")

    def code(site, raw):
        block = bytes.fromhex(raw)
        expect(site, block, f"{len(block)}s")

    def call(site, target):
        expect(site, 0xe8, "B")
        expect(site+1, target-site-5, "i")

    def class_name(table, name):
        string = (".?AV"+name+"@@").encode("ascii")+b"\0"
        expect(read(read(table-4)+12)+8, string, f"{len(string)}s")

    # Both name handlers and the save path must agree about field order.
    for i, (name, pointer, field, setup, parser) in enumerate(FIELDS):
        key = name.encode("ascii")+b"\0"
        expect(read(pointer), key, f"{len(key)}s")
        for start, step in ((0x52485c, 0x25), (0x525210, 0x34)):
            expect(start+step*i+2, pointer)
            expect(start+step*i+10, field)
        expect(0x525b9f+0x22*i+2, field)
        expect(0x525b9f+0x22*i+8, pointer)
        # Quality alone narrows to a word. Its two copies have operand prefixes.
        src = 0x525ff3+9*i
        dst = 0x4dc3f8+9*i
        word = int(i == 3)
        expect(src+2+word, field)
        expect(src+8+2*word, setup, "B")
        expect(dst+2+word, setup, "B")
        expect(dst+5+2*word, parser)
    code(0x52600e, "66 8b 91 a4 00 00 00 66 89 50 68")
    code(0x4dc413, "66 8b 57 68 66 89 96 7c 42 00 00")
    class_name(0x5c5598, "SConfigData")
    class_name(0x5c555c, "SGraphicsData")
    expect(0x5c555c+0x20, 0x524060)
    expect(0x5c555c+0x2c, 0x5240a0)
    call(0x47a00a, 0x446d50)
    call(0x446e92, 0x526050)
    call(0x526085, 0x524260)
    code(0x526090, "89 46 08")
    call(0x47ba75, 0x47c99c)
    code(0x47c9ad, "8b 48 50 8b 01")
    expect(0x5c5598+0x14, 0x5263b0)
    expect(0x5c555c+0x14, 0x525f60)
    code(0x5263bd, "8b 4e 08 57 53 8b 01 ff 50 14")
    code(0x525f60, "83 7c 24 04 02 0f 85 bc 00 00 00")
    code(0x47ba70, "6a 02")
    code(0x47ba85, "ff 52 14")
    expect(0x5c29e4+0x18, 0x480330)
    code(0x48033e, "8b e5 5d c2 04 00")
    call(0x47bace, 0x47ac71)
    code(0x47ae48, "ff 50 28")
    expect(0x4dc818, 0x4dc347)
    expect(0x502dde, 0x4284)
    expect(0x502df0, 0x4288)
    code(0x502de4, "66 8b 50 5a 66 83 fa 01")
    code(0x502dfa, "66 8b 50 5a 66 3b d6")
    code(0x502e07, "f6 40 0c 20")
    # Direct route to span calculation, independent of the shadow selector.
    expect(read(0x5fffcc), b"gfx_landpop\0", "12s")
    expect(0x5244fe, 0x5fffcc)
    code(0x524504, "8d 4e 2c")
    code(0x525f81, "8b 51 2c 89 50 04")
    code(0x4dc36f, "8b 47 04 89 86 18 42 00 00")

    code(0x4dc492, "66 8b 86 7c 42 00 00 66 3b c3")
    code(0x4dc4c7, "66 3d 01 00 75 26")
    code(0x4dc4f3, "66 3d 02 00 75 26")
    call(0x4dc53e, 0x528a80)  # Default constructor for other selector words.
    expect(0x4dc556, 0x472a0)
    expect(0x4dc564, 0x472a4)
    code(0x512ae9, "ff 53 28")
    for level, (site, ctor, store, table, resolve) in enumerate((
            (0x4dc4bd, 0x528a80, 0x528a84, 0x5c5674, 0x5296d3),
            (0x4dc4ec, 0x528ad0, 0x528aff, 0x5c56a4, 0x529933),
            (0x4dc518, 0x528bc0, 0x528bef, 0x5c56d4, 0x529b53))):
        call(site, ctor)
        expect(store+2, table)
        class_name(table, RENDERERS[level])
        for offset in (0x10, 0x14):
            expect(read(read(table+offset)+2), float(1 << level), "f")
        expect(table+0x28, resolve)
    for site, value in ((0x528af3, 0x4020), (0x528be3, 0x10020),
                        (0x52993e, 64), (0x529b5d, 64), (0x4dc56b, 510)):
        expect(site, value)
    for site in (0x52995f, 0x52996b, 0x529b82, 0x529b8e):
        code(site, "0f 8f")
        expect(site+2, (0x529b46 if site < 0x529b53 else 0x529de0)-site-6, "i")
    for site in (0x529f7d, 0x529fad):
        code(site, "03 c0")
    for site in (0x529ffd, 0x52a02d):
        code(site, "c1 e0 02")
    code(0x5299f1, "c1 fa 02 ff 15 d0 e0 79 00")
    code(0x529c16, "c1 fa 02 ff 15 d0 e0 79 00")
    code(0x529afe, "66 c1 e8 02 0f af 45 f4")
    code(0x529d8e, "66 c1 e8 04 0f af 45 ec")
    for site in (0x529b0c, 0x529d9c):
        code(site, "25 ff ff 00 00 c1 e8 08")
    code(0x4dc573, "80 e2 f0 83 e8 02 8a fa")
    return tiers


def options(data):
    """Accept only unique reviewed integer forms. Ignore unrelated settings."""
    result = {}
    for key in [f[0] for f in FIELDS]+["gfx_landpop"]:
        matches = [line.split() for line in data.splitlines()
                   if line.lower().split()[1:2] == [key.encode()]]
        if len(matches) != 1 or len(matches[0]) != 3 or matches[0][0] != b"set":
            raise ValueError(f"missing or ambiguous {key}")
        value = matches[0][2]
        if not re.fullmatch(rb'"[0-9]{1,3}"', value):
            raise ValueError(f"invalid {key}")
        n = int(value[1:-1])
        if n > {"gfx_shadowquality": 2, "gfx_landpop": 255}.get(key, 1):
            raise ValueError(f"unreviewed {key}")
        result[key] = n
    return result


def q2(inputs):
    """Build the held pair independently of the G0-G5 profile registry."""
    ini = ConfigParser(interpolation=None, strict=True)
    ini.optionxform = str
    ini.read_string((HERE/"shadow-q2.ini").read_text(encoding="ascii"))
    if ini.defaults() or ini.sections() != ["Q2"] or dict(ini["Q2"]) != {"game.gfx_shadowquality": "2"}:
        raise ValueError("unexpected Q2 delta")
    pair = render("G1", inputs)
    original = pair["config.cfg"]
    before = options(original)
    if before["gfx_shadowquality"] != 1 or before["gfx_shadowactors"] != 1:
        raise ValueError("unexpected G1 shadow baseline")
    changed = original.replace(b'set gfx_shadowquality "1"', b'set gfx_shadowquality "2"', 1)
    if (digest(changed) != Q2_HASH or options(changed) != dict(before, gfx_shadowquality=2)
            or sum(a != b for a, b in zip(original, changed)) != 1 or len(original) != len(changed)):
        raise ValueError("unexpected Q2 result")
    return {**pair, "config.cfg": changed}


def resolve(samples, weight):
    """One interior texel for the two AA paths. Input is the rasterized byte block."""
    if len(samples) not in (4, 16) or any(type(v) is not int or not 0 <= v <= 255
                                         for v in (*samples, weight)):
        raise ValueError("expected 2x2 or 4x4 byte samples and one row byte")
    index = ((sum(samples)//len(samples))*weight) >> 8
    return ((255-index) & 0xf0) << 8


def work(tiers, quality):
    """Total intermediate sample bytes for one successful clear of each AA slot."""
    if type(quality) is not int or quality not in (1, 2):
        raise ValueError("only AA modes modeled")
    tiers = tuple(tiers)
    if not tiers or any(type(s) is not int or not 1 <= s <= 64 or type(n) is not int or n < 1
                        for n, s in tiers):
        raise ValueError("invalid or unsupported AA dimensions")
    return sum(n*(side << quality)**2 for n, side in tiers)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("incident", type=Path)
    args = parser.parse_args()
    tiers = audit(verify_image(args.image))
    inputs = {name: (args.incident/name).read_bytes() for name in INPUTS}
    original = options(inputs["config.cfg"])
    for profile in IDS:
        if options(render(profile, inputs)["config.cfg"]) != original:
            raise ValueError(f"{profile} changed a graphics control")
    print("Incident and G0-G5", original)
    installed = options((args.image.parent/"config.cfg").read_bytes())
    print("Installed, read only", installed)
    for label, controls in (("Incident", original), ("Installed", installed)):
        span = setup_span(controls["gfx_landpop"])
        print(label, "modeled span and far values", span, sorted(far_values(span)))
    pair = q2(inputs)
    print("Q2 (held)", digest(pair["config.cfg"]), digest(pair["dgVoodoo.conf"]))
    for quality in (1, 2):
        n = 1 << quality
        print(RENDERERS[quality], "output and internal sides", [(s, s*n) for _, s in tiers],
              "full sweep bytes", work(tiers, quality))
        count = n*n
        codes = {resolve([255]*k+[0]*(count-k), 255) for k in range(count+1)}
        print("Distinct lookup words for binary samples at row weight 255", len(codes))


if __name__ == "__main__":
    main()
