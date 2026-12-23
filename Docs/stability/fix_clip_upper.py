"""Correct the upper X clip pointer level in Primal Prey 1.0.0.1.

The horizontal edge clipper at 00528CB0 copies each endpoint into scratch
pairs before bisecting against a limit. The lower clip reads Y correctly as
M(M(slot) + 4). Both upper copies instead read M(M(slot + 4)), the word
beside the slot. In C terms the source wrote *slot[1] where it meant
(*slot)[1]. Beside the last polygon slot the caller has saved its triangle
index, so the December fault dereferenced 608 (0x260) at 00528DCA. The
other upper copy at 00528DDF has the same defect on the high endpoint.

This module rewrites both copies so they use M(M(slot) + 4), keeping every
other byte of the helper. It only writes a patched copy to a destination
that is not the installed game folder. No game execution.
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

IMAGE_BASE = 0x400000
BUILD_SHA256 = '4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278'
ROOT = Path(__file__).resolve().parents[2]
_CANDIDATES = (ROOT / 'Primal Prey',
               ROOT.parent / 'Primal Prey Recomp' / 'Primal Prey',
               ROOT.parent.parent / 'Primal Prey Recomp' / 'Primal Prey')
INSTALLED = next((c for c in _CANDIDATES if (c / 'PrimalPrey.exe').is_file()), _CANDIDATES[0])
DEFAULT = INSTALLED / 'PrimalPrey.exe'

# (virtual address, original bytes, replacement bytes, description)
SITES = (
    (0x528DB0,
     bytes.fromhex('8b5500' '33db' 'be602d7900' '8b12' '8915602d7900'
                   '8b5504' 'bd482d7900' '8b12' '8915642d7900'),
     bytes.fromhex('8b5500' '33db' 'be602d7900' '8b3a' '893d602d7900'
                   '8b5204' 'bd482d7900' '8915642d7900' '9090'),
     'low endpoint Y: M(M(EBP+4)) -> M(M(EBP)+4), fault site 00528DCA'),
    (0x528DDC,
     bytes.fromhex('8b5104' '8b12'),
     bytes.fromhex('8b5204' '6690'),
     'high endpoint Y: M(M(ECX+4)) -> M(M(ECX)+4), second site 00528DDF'),
)
HELPER = (0x528CB0, 0x528E63)


def sections(image):
    """Return (virtual address, virtual size, raw offset, raw size) per section."""
    pe = struct.unpack_from('<I', image, 0x3C)[0]
    if image[pe:pe + 4] != b'PE\0\0':
        raise ValueError('not a PE image')
    count = struct.unpack_from('<H', image, pe + 6)[0]
    optional = struct.unpack_from('<H', image, pe + 20)[0]
    base = struct.unpack_from('<I', image, pe + 52)[0]
    if base != IMAGE_BASE:
        raise ValueError('unexpected image base %08X' % base)
    table = pe + 24 + optional
    out = []
    for i in range(count):
        vsize, va, rsize, raw = struct.unpack_from('<IIII', image, table + 40 * i + 8)
        out.append((IMAGE_BASE + va, vsize, raw, rsize))
    return out


def offset(image, va, length=1):
    for start, vsize, raw, rsize in sections(image):
        if start <= va and va + length <= start + min(vsize or rsize, rsize):
            return raw + va - start
    raise ValueError('address %08X not file-backed' % va)


def site_state(image, site):
    va, old, new, _ = site
    at = offset(image, va, len(old))
    found = bytes(image[at:at + len(old)])
    return 'original' if found == old else 'patched' if found == new else 'unknown'


def status(image):
    states = {site_state(image, s) for s in SITES}
    return states.pop() if len(states) == 1 else 'mixed'


def patch(image):
    """Return patched bytes. Raises unless every site is original or patched."""
    out = bytearray(image)
    for site in SITES:
        state = site_state(out, site)
        if state == 'unknown':
            raise ValueError('unexpected bytes at %08X' % site[0])
        at = offset(out, site[0], len(site[1]))
        out[at:at + len(site[2])] = site[2]
    return bytes(out)


def _inside(path, folder):
    try:
        path.resolve().relative_to(folder.resolve())
        return True
    except ValueError:
        return False


def write_copy(source, destination, protected=(INSTALLED,)):
    """Write a patched copy. Never into the source folder or a protected folder."""
    source, destination = Path(source), Path(destination)
    folders = [source.parent, *map(Path, protected)]
    if any(_inside(destination, f) for f in folders):
        raise PermissionError('refusing to write inside %s' % destination.parent)
    if destination.exists():
        raise FileExistsError(destination)
    image = source.read_bytes()
    digest = hashlib.sha256(image).hexdigest().upper()
    if digest != BUILD_SHA256:
        raise ValueError('source is not original build 1.0.0.1: %s' % digest)
    if status(image) != 'original':
        raise ValueError('source sites are not original')
    patched = patch(image)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(patched)
    return hashlib.sha256(patched).hexdigest().upper()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--exe', type=Path, default=DEFAULT)
    parser.add_argument('--out', type=Path, help='write a patched copy here')
    args = parser.parse_args(argv)
    image = args.exe.read_bytes()
    print('Image %s sha256 %s' % (args.exe.name, hashlib.sha256(image).hexdigest().upper()))
    for site in SITES:
        print('Site %08X %s: %s' % (site[0], site_state(image, site), site[3]))
    print('Status', status(image))
    if args.out:
        print('Wrote %s sha256 %s' % (args.out, write_copy(args.exe, args.out)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
