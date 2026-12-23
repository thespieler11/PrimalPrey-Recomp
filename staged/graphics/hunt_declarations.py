"""Audit direct indexed queue stores and the sort in the pinned image, offline."""
import argparse
from pathlib import Path
from struct import unpack_from

from hunt_group_budget import check_queue
from hunt_view import verify_image
from projection import BASE


def field_mask(stores):
    """Track every byte covered, including a possible wider store spanning +2."""
    touched = set()
    for offset, width in stores:
        if width not in (1, 2, 4) or not 0 <= offset <= 12-width:
            raise ValueError("store outside reviewed record")
        touched.update(range(offset, offset+width))
    return "".join("W" if i in touched else "." for i in range(12))


def audit(data):
    from capstone import (CS_AC_WRITE, CS_ARCH_X86, CS_MODE_32, CS_OP_IMM,
                          CS_OP_MEM, CS_OP_REG, Cs)

    check_queue(data)
    decoder = Cs(CS_ARCH_X86, CS_MODE_32)
    decoder.detail = True

    def instructions(start, end):
        code = tuple(decoder.disasm(data[start-BASE:end-BASE], start))
        if not code or code[-1].address+code[-1].size != end:
            raise ValueError(f"invalid instruction boundary near {end:X}")
        return code

    # These are straight-line regions except for the vertex reserve in tag 0x47.
    # Each fresh queue pointer load must lead to one indexed store before reuse.
    def direct_fields(start, end, tag):
        pending = None
        stores = []
        for op in instructions(start, end):
            args = op.operands
            if (op.mnemonic == "mov" and args[0].type == CS_OP_REG
                    and args[1].type == CS_OP_MEM and args[1].mem.disp == 0x47290):
                if pending is not None:
                    raise ValueError("unresolved queue register")
                pending = args[0].reg
            elif pending is not None:
                if (op.mnemonic == "mov" and args[0].type == CS_OP_MEM
                        and args[0].mem.base == pending and args[0].mem.scale == 4):
                    offset = args[0].mem.disp
                    if offset == 4 and (args[1].type != CS_OP_IMM or args[1].imm != tag):
                        raise ValueError("unexpected record tag")
                    stores.append((offset, args[0].size))
                    pending = None
                elif pending in op.regs_access()[1] or op.mnemonic == "call":
                    raise ValueError("queue register lost before store")
        if pending is not None:
            raise ValueError("unused pointer load")
        return field_mask(stores)

    sites = ((0x37, 0x4fb03c, 0x4fb0f5, "WWWWW...WWWW"),
             (1, 0x4fd95a, 0x4fd9a9, "WW..W...WW.."),
             (6, 0x4fd9ba, 0x4fda09, "WW..W...WW.."),
             (0x47, 0x50ac6f, 0x50acd7, "WW..W...WW.."))
    for tag, start, end, expected in sites:
        mask = direct_fields(start, end, tag)
        if mask != expected:
            raise ValueError(f"unexpected field coverage at {start:X}")
        print(f"Tag {tag:#04x} direct writes +0 through +B  {mask}")

    # Count explicit direct reads of the pointer in the full late producers,
    # including the portion of 0x47 after the source field has been filled.
    for start, end, expected in ((0x4fd2c0, 0x4fde16, 6), (0x50a660, 0x50b151, 3)):
        refs = sum(arg.type == CS_OP_MEM and arg.mem.disp == 0x47290
                   for op in instructions(start, end) for arg in op.operands)
        if refs != expected:
            raise ValueError("unexpected direct queue reference")

    for start, end, triples in ((0x4fe480, 0x4fe992, 12), (0x5171e0, 0x517400, 2)):
        writes = []
        for op in instructions(start, end):
            for arg in op.operands:
                if (arg.type == CS_OP_MEM and arg.access & CS_AC_WRITE
                        and decoder.reg_name(arg.mem.base) != "esp"):
                    if op.mnemonic != "mov" or arg.size != 4:
                        raise ValueError("unexpected sort store")
                    writes.append((arg.mem.base, arg.mem.disp))
        if len(writes) != 3*triples:
            raise ValueError("unexpected number of sort stores")
        for k in range(0, len(writes), 3):
            if writes[k:k+3] != [(writes[k][0], offset) for offset in (0, 4, 8)]:
                raise ValueError("sort store does not cover a complete record")
        print(f"Sort {start:X} non-stack store triples  {triples}")

    for site, value in ((0x5c0ee0, 1.), (0x5c0bf8, 0.)):
        if unpack_from("<d", data, site-BASE)[0] != value:
            raise ValueError("unexpected split endpoint")
    for site, value in ((0x4fd94f, 0x5c0ee0), (0x4fd9af, 0x5c0bf8),
                        (0x4fdbaa, 0x5c0ee0), (0x4fdc1d, 0x5c0bf8),
                        (0x4fd763, 0x71ec), (0x4fda0b, 0x47344)):
        if unpack_from("<I", data, site-BASE)[0] != value:
            raise ValueError(f"unexpected split operand at {site:X}")
    for site, end, offset in ((0x4fec38, 0x4fec3c, 2), (0x4fedf6, 0x4fedfc, 2)):
        op, = instructions(site, end)
        if not any(a.type == CS_OP_MEM and a.size == 2 and a.mem.disp == offset for a in op.operands):
            raise ValueError("missing batch declaration read")
    print("Checked split endpoints and two batch declaration reads. No live values inferred.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    audit(verify_image(parser.parse_args().image))


if __name__ == "__main__":
    main()
