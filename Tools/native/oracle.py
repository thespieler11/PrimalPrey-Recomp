"""Compare synthetic PreyCore outputs with three isolated x86 vector helpers.

This program accepts only a hash-pinned scratch .bin. It does not start a game,
load a PE into the OS, call an import, or accept arbitrary entry points.
"""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import struct
import sys

import capstone
import pefile
from unicorn import (
    Uc, UcError, UC_ARCH_X86, UC_MODE_32, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE,
)
from unicorn import x86_const as x86

BASE = 0x400000
BUILD = "4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278"
PAGE = 4096
INPUT = 0x1000000
OUTPUT = 0x1100000
STACK = 0x1200000
ESP = STACK + PAGE - 16
COUNT = 68
RECORD = 32 * 4  # a[3], b[3], scalar, matrix[16], three results[3]
PADDING = b"\xa5" * 16


@dataclass(frozen=True)
class Helper:
    name: str
    start: int
    end: int
    setup: int
    cell: int
    operation: str


HELPERS = (
    Helper("subtract", 0x5BB470, 0x5BB48B, 0x5BA02F, 0x79E0B4, "subps"),
    Helper("scale", 0x5BB650, 0x5BB66E, 0x5BA043, 0x79E0BC, "mulps"),
    Helper("transform", 0x5BB840, 0x5BB88D, 0x5BA057, 0x79E0C4, "addps"),
)


def load_image(path: Path) -> bytes:
    if path.suffix.lower() != ".bin" or path.stat().st_size != 2240597:
        raise ValueError("expected a private 1.0.0.1 scratch .bin")
    data = path.read_bytes()
    if sha256(data).hexdigest() != BUILD:
        raise ValueError("scratch image hash mismatch")
    return data


def helper_code(pe, helper: Helper) -> bytes:
    if pe.FILE_HEADER.Machine != 0x14C or pe.OPTIONAL_HEADER.ImageBase != BASE:
        raise ValueError("expected x86 PE32 at 00400000")
    rva = helper.start - BASE
    section = pe.get_section_by_rva(rva)
    if section is None or not section.Characteristics & 0x20000000:
        raise ValueError("helper outside executable section")
    setup = pe.get_data(helper.setup - BASE, 10)
    # A setup assignment must pair exactly this helper with this dispatch cell.
    if struct.unpack("<BIBI", setup) != (0xB8, helper.start, 0xA3, helper.cell):
        raise ValueError(f"{helper.name}: unexpected dispatch assignment")
    code = pe.get_data(rva, helper.end - helper.start)
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    instructions = list(decoder.disasm(code, helper.start))
    allowed = {"mov", "movups", "movss", "movlps", "movhlps", "shufps", "subps", "mulps", "addps"}
    if (not instructions or sum(i.size for i in instructions) != helper.end - helper.start
            or any(i.mnemonic not in allowed for i in instructions[:-1])
            or instructions[-1].mnemonic != "ret" or int(instructions[-1].op_str, 0) != 4
            or helper.operation not in [i.mnemonic for i in instructions]):
        raise ValueError(f"{helper.name}: review instruction span or calling convention")
    return code


def records(blob: bytes) -> list[bytes]:
    if len(blob) != 4 + COUNT * RECORD or blob[:4] != b"PPV1":
        raise ValueError("incomplete or incompatible vector fixture")
    rows = [blob[i:i + RECORD] for i in range(4, len(blob), RECORD)]
    if rows[1][:12] != struct.pack("<3f", -0.0, 0.0, -0.0):
        raise ValueError("missing signed-zero case or wrong byte order")
    if struct.unpack_from("<f", rows[3], 28)[0] != 16777216:
        raise ValueError("missing cancellation case")
    if len(set(row[:92] for row in rows)) != COUNT:
        raise ValueError("duplicate fixture input")
    return rows


class VectorOracle:
    def __init__(self, helper: Helper, code: bytes):
        self.helper = helper
        self.mu = mu = Uc(UC_ARCH_X86, UC_MODE_32)
        page = helper.start & ~(PAGE - 1)
        self.stop = page + PAGE - 16
        mu.mem_map(page, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.mem_write(helper.start, code)
        mu.mem_protect(page, PAGE, UC_PROT_READ | UC_PROT_EXEC)
        mu.mem_map(INPUT, PAGE, UC_PROT_READ)
        mu.mem_map(OUTPUT, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.mem_map(STACK, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        # Enable SSE, masked exceptions, nearest-even, no denormal flushing.
        mu.reg_write(x86.UC_X86_REG_CR0, mu.reg_read(x86.UC_X86_REG_CR0) & ~0xC)
        mu.reg_write(x86.UC_X86_REG_CR4, mu.reg_read(x86.UC_X86_REG_CR4) | 0x200)

    def evaluate(self, row: bytes) -> bytes:
        mu = self.mu
        # The binary's vector loads can read 16 bytes. Supply a zero fourth lane
        # without relying on a particular C++ Point layout or adjacent object.
        mu.mem_write(INPUT, row[:12] + bytes(4) + row[12:24] + bytes(4) + row[28:92])
        mu.mem_write(OUTPUT, PADDING + bytes([0xCC]) * 12 + PADDING)
        if self.helper.name == "subtract":
            arg = INPUT + 16
        elif self.helper.name == "scale":
            arg = struct.unpack_from("<I", row, 24)[0]
        else:
            arg = INPUT + 32
        mu.mem_write(ESP, struct.pack("<II", self.stop, arg))
        mu.reg_write(x86.UC_X86_REG_MXCSR, 0x1F80)
        mu.reg_write(x86.UC_X86_REG_ECX, OUTPUT + 16)
        mu.reg_write(x86.UC_X86_REG_EDX, INPUT)
        mu.reg_write(x86.UC_X86_REG_ESP, ESP)
        mu.emu_start(self.helper.start, self.stop, count=48)
        if (mu.reg_read(x86.UC_X86_REG_EIP) != self.stop
                or mu.reg_read(x86.UC_X86_REG_ESP) != ESP + 8):
            raise ValueError(f"{self.helper.name}: wrong return or stack cleanup")
        result = bytes(mu.mem_read(OUTPUT, 44))
        if result[:16] != PADDING or result[28:] != PADDING:
            raise ValueError(f"{self.helper.name}: output exceeded three floats")
        return result[16:28]


def compare(image: Path, vectors: Path) -> None:
    pe = pefile.PE(data=load_image(image), fast_load=True)
    try:
        rows = records(vectors.read_bytes())
        for column, helper in enumerate(HELPERS):
            runner = VectorOracle(helper, helper_code(pe, helper))
            offset = 92 + 12 * column
            for index, row in enumerate(rows):
                expected = runner.evaluate(row)
                actual = row[offset:offset + 12]
                if expected != actual:
                    raise ValueError(
                        f"{helper.name} case {index}: x86={expected.hex()} core={actual.hex()}")
            print(f"{helper.name} {helper.start:08X} {len(rows)}/{len(rows)} bit-exact")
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
        print(f"parity check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
