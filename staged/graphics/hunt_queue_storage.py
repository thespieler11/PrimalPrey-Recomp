"""Read allocation requests for setup, camera override and restore. Never invoke them."""
import argparse
from pathlib import Path
from struct import unpack_from

from hunt_capacity import check_routes
from hunt_view import verify_image
from projection import BASE

# Pointer field and bytes per entry, in allocation order.
FIELDS = ((0x4734c, 44), (0x47340, 12), (0x47358, 44), (0x47364, 24),
          (0x4728c, 12), (0x47290, 12), (0x4737c, 44), (0x71dc, 2))


def request(data, push, call, store, field, stride):
    op, size = unpack_from("<BI", data, push-BASE)
    if op != 0x68 or not size or size % stride:
        raise ValueError(f"unexpected allocation size at {push:X}")
    op, delta = unpack_from("<Bi", data, call-BASE)
    if op != 0xe8 or call+5+delta != 0x59aace:
        raise ValueError(f"unexpected allocator at {call:X}")
    op, dest = unpack_from("<2sI", data, store-BASE)
    if op != b"\x89\x86" or dest != field:
        raise ValueError(f"unexpected destination at {store:X}")
    return size//stride


def allocation_sites(route, span):
    """Return push, allocator call and result store VAs for this path."""
    if type(span) is not int or not 1 <= span <= 0x7fffffff:
        raise ValueError("positive span required")
    if route == "setup":
        return ((0x4f35a8, 0x4f35bd, 0x4f35c7), (0x4f35c2, 0x4f35d7, 0x4f35e1),
                (0x4f35dc, 0x4f35f1, 0x4f35fb), (0x4f35f6, 0x4f360b, 0x4f3615),
                (0x4f3610, 0x4f361b, 0x4f3620), (0x4f3626, 0x4f362b, 0x4f3635),
                (0x4f36a1, 0x4f36b0, 0x4f36ba), (0x4f36b5, 0x4f36d2, 0x4f36d7))
    if route == "restore":
        return tuple((p, p+11, p+21) for p in range(0x4fdfa1, 0x4fdfe1, 16)) + (
            (0x4fdfe1, 0x4fdfec, 0x4fdff6), (0x4fdff1, 0x4fdffc, 0x4fe006),
            (0x4fe001, 0x4fe00c, 0x4fe016), (0x4fe011, 0x4fe02e, 0x4fe033))
    if route != "override":
        raise ValueError("unknown camera route")
    first = 0x4fe228 if span < 100 else 0x4fe289 if span < 250 else 0x4fe2e0
    # The first call follows the push immediately. The middle calls interleave
    # stores for the prior results. All three branches share the last three calls.
    offsets = ((0, 5, 15), (10, 21, 31), (26, 37, 47), (42, 53, 63), (58, 69, 74))
    return tuple((first+p, first+c, first+s) for p, c, s in offsets) + (
        (first+80, 0x4fe335, 0x4fe33f),
        (0x4fe33a, 0x4fe345, 0x4fe34f), (0x4fe34a, 0x4fe355, 0x4fe35a))


def storage(data, route, span):
    sites = allocation_sites(route, span)
    if len(sites) != len(FIELDS):
        raise ValueError("missing storage request")
    return tuple(request(data, *site, *field) for site, field in zip(sites, FIELDS))


def verify_branches(data):
    check_routes(data)
    for site, expected in ((0x4fde37, "83 ff 01 0f 8d 33 02 00 00"),
                           (0x4fe21a, "8b 86 18 42 00 00"),
                           (0x4fe223, "83 f8 64 7d 5a"),
                           (0x4fe282, "3d fa 00 00 00 7d 57")):
        raw = bytes.fromhex(expected)
        if data[site-BASE:site-BASE+len(raw)] != raw:
            raise ValueError(f"unexpected camera branch at {site:X}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    data = verify_image(args.image)
    verify_branches(data)
    print("Entries requested at pointer fields", *(f"+{field:X}" for field, _ in FIELDS))
    for route, span in (("setup", 22), ("override", 99), ("override", 100),
                        ("override", 200), ("override", 249), ("override", 250), ("restore", 22)):
        print(route, span, *storage(data, route, span))


if __name__ == "__main__":
    main()
