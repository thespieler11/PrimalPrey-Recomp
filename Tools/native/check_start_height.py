"""Compare synthetic pp::applyStartHeight outputs with isolated x86 004050B8.

This program accepts only a hash-pinned 1.0.0.1 scratch .bin and fixed helper
ranges. It does not load imports, patch code, or accept arbitrary entry points.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct
import sys

import pefile
from unicorn import (
    Uc, UcError, UC_ARCH_X86, UC_HOOK_MEM_WRITE, UC_MODE_32,
    UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE,
)
from unicorn import x86_const as x86

from oracle import BASE, PAGE, load_image

ENTRY = 0x004050B8
STOP = 0x00405198
QUERY = 0x1000000
POSITION = 0x1100000
POS_ADDR = POSITION + 16
STACK = 0x1200000
START_ESP = STACK + PAGE - 0x40
RET_SENTINEL = 0xDEAD0000
MAX_STEPS = 512

TAG = b"PPS1"
COUNT = 256
RECORD_SIZE = struct.calcsize("<3fddI3fB")
PADDING = b"\xa5" * 16
NEG_ZERO_F32 = struct.pack("<f", -0.0)
NEG_ZERO_F64 = struct.pack("<d", -0.0)
POS_ZERO_F64 = struct.pack("<d", 0.0)


@dataclass(frozen=True)
class CodeSpan:
    name: str
    start: int
    end: int


SPANS = (
    CodeSpan("applyStartHeight", 0x004050B8, 0x00405198),
    CodeSpan("setY", 0x00403140, 0x0040315D),
    CodeSpan("posHelper", 0x004031A0, 0x004031B8),
    CodeSpan("queryHeights", 0x00403EC0, 0x00403F1E),
    CodeSpan("queryFlags", 0x00403F4D, 0x00403F8F),
)


def extract_pages(pe: pefile.PE) -> dict[int, bytes]:
    if (pe.FILE_HEADER.Machine != 0x14C
            or pe.OPTIONAL_HEADER.Magic != 0x10B
            or pe.OPTIONAL_HEADER.ImageBase != BASE):
        raise ValueError("expected x86 PE32 at 00400000")
    pages: dict[int, bytearray] = {}
    for span in SPANS:
        size = span.end - span.start
        if span.start < BASE or size <= 0:
            raise ValueError(f"{span.name}: invalid span")
        rva = span.start - BASE
        section = pe.get_section_by_rva(rva)
        if section is None or not (section.Characteristics & 0x20000000):
            raise ValueError(f"{span.name}: outside executable section")
        sec_size = (min(section.SizeOfRawData, section.Misc_VirtualSize)
                    if section.Misc_VirtualSize else section.SizeOfRawData)
        if rva + size > section.VirtualAddress + sec_size:
            raise ValueError(f"{span.name}: extends past executable section")
        code = pe.get_data(rva, size)
        if len(code) != size:
            raise ValueError(f"{span.name}: short code read")
        first_page = span.start & ~(PAGE - 1)
        last_page = (span.end - 1) & ~(PAGE - 1)
        for page in range(first_page, last_page + 1, PAGE):
            buf = pages.setdefault(page, bytearray([0xCC] * PAGE))
            lo = max(span.start, page)
            hi = min(span.end, page + PAGE)
            buf[lo - page:hi - page] = code[lo - span.start:hi - span.start]
    return {page: bytes(buf) for page, buf in sorted(pages.items())}


def parse_fixture(blob: bytes) -> list[bytes]:
    if len(blob) != 4 + COUNT * RECORD_SIZE or blob[:4] != TAG:
        raise ValueError("incomplete or incompatible start-height fixture")
    rows = [blob[i:i + RECORD_SIZE] for i in range(4, len(blob), RECORD_SIZE)]
    if len({row[:32] for row in rows}) != COUNT:
        raise ValueError("duplicate fixture inputs")
    assigned_vals = {row[44] for row in rows}
    if not assigned_vals.issubset({0, 1}) or assigned_vals != {0, 1}:
        raise ValueError("invalid or uniform assigned flags")
    flags_list = [struct.unpack_from("<I", row, 28)[0] for row in rows]
    if len({f & 0xF for f in flags_list}) != 16:
        raise ValueError("fixture must cover all 16 low flag masks")
    highs = {f & ~0xF for f in flags_list}
    if len(highs) < 2 or 0 not in highs or not any(highs):
        raise ValueError("fixture must include zero and nonzero high masks")
    init_ys = {row[4:8] for row in rows}
    if (len(init_ys) < 2 or NEG_ZERO_F32 not in init_ys
            or not any(struct.unpack("<f", b)[0] < 0.0 for b in init_ys)):
        raise ValueError("fixture initial Y lacks signed zero or negative value")
    pairs = {(row[12:20], row[20:28]) for row in rows}
    if len(pairs) < 4 or any(a == b for a, b in pairs):
        raise ValueError("fixture must include at least four unequal query pairs")
    all_doubles = {b for pair in pairs for b in pair}
    if NEG_ZERO_F64 not in all_doubles or POS_ZERO_F64 not in all_doubles:
        raise ValueError("fixture pairs must include signed and positive zero")
    vals = [struct.unpack("<d", b)[0] for b in all_doubles]
    if not any(v < 0.0 for v in vals):
        raise ValueError("fixture pairs must include negative values")
    if not any(struct.unpack("<f", struct.pack("<f", v))[0] != v for v in vals):
        raise ValueError("fixture pairs must include binary32-rounded values")
    return rows


class StartHeightOracle:
    def __init__(self, pages: dict[int, bytes]) -> None:
        self.mu = mu = Uc(UC_ARCH_X86, UC_MODE_32)
        for page, data in pages.items():
            mu.mem_map(page, PAGE, UC_PROT_READ | UC_PROT_WRITE)
            mu.mem_write(page, data)
            mu.mem_protect(page, PAGE, UC_PROT_READ | UC_PROT_EXEC)
        mu.mem_map(QUERY, PAGE, UC_PROT_READ)
        mu.mem_map(POSITION, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.mem_map(STACK, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.reg_write(x86.UC_X86_REG_CR0, mu.reg_read(x86.UC_X86_REG_CR0) & ~0xC)
        self.writes: list[tuple[int, int]] = []
        mu.hook_add(
            UC_HOOK_MEM_WRITE, self._on_write,
            begin=POSITION, end=POSITION + PAGE - 1,
        )

    def _on_write(self, uc, access, address, size, value, user_data) -> None:
        self.writes.append((address, size))

    def evaluate(self, row: bytes) -> tuple[bytes, int]:
        mu = self.mu
        init_xyz = row[0:12]
        query_buf = row[12:20] + row[20:28] + bytes(0x70) + row[28:32]
        mu.mem_write(QUERY, query_buf)
        mu.mem_write(POSITION, PADDING + init_xyz + PADDING)
        mu.mem_write(STACK, bytes(PAGE))
        mu.mem_write(START_ESP, struct.pack("<6I", RET_SENTINEL, POS_ADDR, QUERY, 0, 1, 0))
        for reg in (
            x86.UC_X86_REG_EAX, x86.UC_X86_REG_EBX, x86.UC_X86_REG_ECX,
            x86.UC_X86_REG_EDX, x86.UC_X86_REG_ESI, x86.UC_X86_REG_EDI,
            x86.UC_X86_REG_EBP,
        ):
            mu.reg_write(reg, 0)
        mu.reg_write(x86.UC_X86_REG_ESP, START_ESP)
        mu.reg_write(x86.UC_X86_REG_EFLAGS, 0x202)
        # Win32 x87 nearest-even, all exceptions masked, empty register stack.
        mu.reg_write(x86.UC_X86_REG_FPCW, 0x027F)
        mu.reg_write(x86.UC_X86_REG_FPSW, 0)
        mu.reg_write(x86.UC_X86_REG_FPTAG, 0xFFFF)
        self.writes.clear()

        mu.emu_start(ENTRY, STOP, count=MAX_STEPS)
        if (mu.reg_read(x86.UC_X86_REG_EIP) != STOP
                or mu.reg_read(x86.UC_X86_REG_ESP) != START_ESP - 4
                or mu.reg_read(x86.UC_X86_REG_EBP) != START_ESP - 4):
            raise ValueError("unexpected stop EIP or stack frame state")
        for addr, size in self.writes:
            if addr != POS_ADDR + 4 or size != 4:
                raise ValueError(f"unexpected position write at {addr:08X} size={size}")
        result = bytes(mu.mem_read(POSITION, 44))
        if result[:16] != PADDING or result[28:44] != PADDING:
            raise ValueError("position guard bytes modified")
        return result[16:28], len(self.writes)


def compare(image: Path, vectors: Path) -> None:
    pe = pefile.PE(data=load_image(image), fast_load=True)
    try:
        pages = extract_pages(pe)
        rows = parse_fixture(vectors.read_bytes())
        runner = StartHeightOracle(pages)
        for index, row in enumerate(rows):
            x86_xyz, write_count = runner.evaluate(row)
            core_xyz = row[32:44]
            core_assigned = row[44]
            if write_count != core_assigned or x86_xyz != core_xyz:
                flags = struct.unpack_from("<I", row, 28)[0]
                raise ValueError(
                    f"case {index} flags={flags:08X}: "
                    f"x86=({x86_xyz.hex()}, writes={write_count}) "
                    f"core=({core_xyz.hex()}, assigned={core_assigned})"
                )
        print(f"applyStartHeight {ENTRY:08X} {len(rows)}/{len(rows)} bit-exact")
    finally:
        pe.close()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--vectors", type=Path, required=True)
    args = parser.parse_args()
    try:
        compare(args.image, args.vectors)
    except (OSError, ValueError, UcError, pefile.PEFormatError, struct.error) as error:
        print(f"start-height parity check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
