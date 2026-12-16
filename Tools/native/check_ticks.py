"""Compare synthetic pp::elapsedTicks outputs with isolated x86 0045D518.

This program accepts only a hash-pinned 1.0.0.1 scratch .bin and fixed code
spans. It does not call imports, patch bytes, run the log block, or accept
arbitrary entry points.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct
import sys

import capstone
from capstone import x86 as cs_x86
import pefile
from unicorn import (
    Uc, UcError, UC_ARCH_X86, UC_HOOK_CODE, UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE, UC_MODE_32, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE,
)
from unicorn import x86_const as x86

from oracle import BASE, PAGE, load_image

ENTRY = 0x0045D518
LOG_SKIP_START = 0x0045D53F
LOG_SKIP_END = 0x0045D54F
STOP = 0x0045D559

THRESHOLD_BRANCH = 0x0045D52B
GUARD_BRANCH = 0x0045D534
BYPASS_JUMP = 0x0045D53D
PASS_THROUGH_TARGET = 0x0045D556

CODE_PAGE = ENTRY & ~(PAGE - 1)
PREV_VA = 0x0070EDC0
PREV_PAGE = PREV_VA & ~(PAGE - 1)
STACK_PAGE = 0x01200000
FRAME_EBP = STACK_PAGE + 0x800
FRAME_ESP = FRAME_EBP - 0x20
NOW_SLOT = FRAME_EBP - 4
DELTA_SLOT = FRAME_EBP - 8
LOG_RESULT_SLOT = FRAME_EBP - 0x10

MAX_STEPS = 32
PAGE_GUARD = bytes([0xA5]) * PAGE

TAG = b"PPT1"
VERSION = 1
EXPECTED_COUNT = 144
HEADER_FORMAT = "<4sII"
HEADER_SIZE = struct.calcsize(HEADER_FORMAT)
RECORD_FORMAT = "<3I"
RECORD_SIZE = struct.calcsize(RECORD_FORMAT)

UINT32_MAX = 0xFFFFFFFF
INT32_MAX = 0x7FFFFFFF
HIGH_BIT = 0x80000000

REQUIRED_PREVIOUS = (
    0, 1, 12345, 0x12345678, 0x7FFFFF00, INT32_MAX,
    HIGH_BIT, 0x89ABCDEF, 0xFFFFFC17, 0xFFFFFC18, 0xFFFFFFF0, UINT32_MAX,
)

REQUIRED_DELTAS = (
    0, 1, 16, 99, 100, 999, 1000, 1001, 1002,
    INT32_MAX, HIGH_BIT, UINT32_MAX,
)

EXPECTED_PAIRS = frozenset(
    ((prev + delta) & UINT32_MAX, prev)
    for prev in REQUIRED_PREVIOUS
    for delta in REQUIRED_DELTAS
)

PASS_THROUGH_TRACE = (
    0x0045D518,
    0x0045D51B,
    0x0045D521,
    0x0045D524,
    0x0045D52B,
    0x0045D556,
)

CLAMP_TRACE = (
    0x0045D518,
    0x0045D51B,
    0x0045D521,
    0x0045D524,
    0x0045D52B,
    0x0045D52D,
    0x0045D532,
    0x0045D534,
    0x0045D536,
    0x0045D53D,
    0x0045D54F,
    0x0045D556,
)

SENTINEL_EAX = 0xA1000001
SENTINEL_EBX = 0xA1000002
SENTINEL_ECX = 0xA1000003
SENTINEL_EDX = 0xA1000004
SENTINEL_ESI = 0xA1000005
SENTINEL_EDI = 0xA1000006


@dataclass(frozen=True)
class CodeSpan:
    name: str
    start: int
    end: int
    addresses: tuple[int, ...]


SUPPORTED_SPANS = (
    CodeSpan(
        "elapsedCompareAndGuard",
        ENTRY,
        LOG_SKIP_START,
        (
            0x0045D518, 0x0045D51B, 0x0045D521, 0x0045D524, 0x0045D52B,
            0x0045D52D, 0x0045D532, 0x0045D534, 0x0045D536, 0x0045D53D,
        ),
    ),
    CodeSpan(
        "clampAndLoad",
        LOG_SKIP_END,
        STOP,
        (0x0045D54F, 0x0045D556),
    ),
)

ALLOWED_DATA_AND_ARITH_INSNS = frozenset((
    cs_x86.X86_INS_MOV,
    cs_x86.X86_INS_SUB,
    cs_x86.X86_INS_CMP,
    cs_x86.X86_INS_TEST,
))
ALLOWED_BRANCH_INSNS = frozenset((
    cs_x86.X86_INS_JBE,
    cs_x86.X86_INS_JE,
    cs_x86.X86_INS_JMP,
))
ALLOWED_INSNS = ALLOWED_DATA_AND_ARITH_INSNS | ALLOWED_BRANCH_INSNS
FORBIDDEN_GROUPS = (
    capstone.CS_GRP_CALL,
    capstone.CS_GRP_RET,
    capstone.CS_GRP_INT,
    capstone.CS_GRP_IRET,
    capstone.CS_GRP_PRIVILEGE,
)
ALLOWED_FRAME_OFFSETS = frozenset((
    NOW_SLOT - FRAME_EBP,
    DELTA_SLOT - FRAME_EBP,
    LOG_RESULT_SLOT - FRAME_EBP,
))
EXPECTED_BRANCHES = {
    THRESHOLD_BRANCH: (cs_x86.X86_INS_JBE, PASS_THROUGH_TARGET),
    GUARD_BRANCH: (cs_x86.X86_INS_JE, LOG_SKIP_START),
    BYPASS_JUMP: (cs_x86.X86_INS_JMP, LOG_SKIP_END),
}


def _check_pe_bounds(pe: pefile.PE) -> None:
    if (pe.FILE_HEADER.Machine != 0x14C
            or pe.OPTIONAL_HEADER.Magic != 0x10B
            or pe.OPTIONAL_HEADER.ImageBase != BASE):
        raise ValueError("expected x86 PE32 at 00400000")

    if not (ENTRY < LOG_SKIP_START < LOG_SKIP_END < STOP):
        raise ValueError("invalid supported-span or excluded log-block bounds")

    total_size = STOP - ENTRY
    rva = ENTRY - BASE
    section = pe.get_section_by_rva(rva)
    if section is None or not (section.Characteristics & 0x20000000):
        raise ValueError("elapsed-tick spans outside executable section")
    sec_size = (min(section.SizeOfRawData, section.Misc_VirtualSize)
                if section.Misc_VirtualSize else section.SizeOfRawData)
    if rva + total_size > section.VirtualAddress + sec_size:
        raise ValueError("elapsed-tick spans extend past executable section")

    for dir_index in (1, 12):
        if dir_index < len(pe.OPTIONAL_HEADER.DATA_DIRECTORY):
            directory = pe.OPTIONAL_HEADER.DATA_DIRECTORY[dir_index]
            if directory.VirtualAddress and directory.Size:
                dir_lo = BASE + directory.VirtualAddress
                dir_hi = dir_lo + directory.Size
                if PREV_VA < dir_hi and PREV_VA + 4 > dir_lo:
                    raise ValueError("previous-tick global overlaps import directory")


def _validate_span(
    decoder: capstone.Cs,
    span: CodeSpan,
    span_bytes: bytes,
    seen_branches: set[int],
) -> None:
    insns = list(decoder.disasm(span_bytes, span.start))
    cursor = span.start
    for insn in insns:
        if insn.address != cursor or insn.size <= 0:
            raise ValueError(f"{span.name} non-contiguous instruction decode at {insn.address:08X}")
        cursor += insn.size
        if any(insn.group(group) for group in FORBIDDEN_GROUPS):
            raise ValueError(f"{span.name} forbidden control transfer at {insn.address:08X}")
        if insn.id not in ALLOWED_INSNS:
            raise ValueError(f"{span.name} disallowed instruction class at {insn.address:08X}")
        is_jump = insn.group(capstone.CS_GRP_JUMP) or insn.id in ALLOWED_BRANCH_INSNS
        if is_jump:
            if len(insn.operands) != 1 or insn.operands[0].type != cs_x86.X86_OP_IMM:
                raise ValueError(f"{span.name} indirect branch at {insn.address:08X}")
            expected = EXPECTED_BRANCHES.get(insn.address)
            if expected is None:
                raise ValueError(f"{span.name} unexpected branch at {insn.address:08X}")
            expected_id, expected_target = expected
            target = insn.operands[0].imm & UINT32_MAX
            if insn.id != expected_id or target != expected_target:
                raise ValueError(f"{span.name} branch mismatch at {insn.address:08X}")
            seen_branches.add(insn.address)
        else:
            if insn.address in EXPECTED_BRANCHES:
                raise ValueError(f"{span.name} missing branch at {insn.address:08X}")
            for op in insn.operands:
                if op.type not in (cs_x86.X86_OP_REG, cs_x86.X86_OP_IMM, cs_x86.X86_OP_MEM):
                    raise ValueError(f"{span.name} unsupported operand type at {insn.address:08X}")
                if op.type == cs_x86.X86_OP_MEM:
                    if (op.mem.segment != cs_x86.X86_REG_INVALID
                            or op.mem.index != cs_x86.X86_REG_INVALID
                            or op.size != 4):
                        raise ValueError(f"{span.name} unsupported memory operand at {insn.address:08X}")
                    is_prev = (
                        op.mem.base == cs_x86.X86_REG_INVALID
                        and (op.mem.disp & UINT32_MAX) == PREV_VA
                    )
                    is_frame = (
                        op.mem.base == cs_x86.X86_REG_EBP
                        and op.mem.disp in ALLOWED_FRAME_OFFSETS
                    )
                    if not (is_prev or is_frame):
                        raise ValueError(f"{span.name} unexpected memory target at {insn.address:08X}")

    if cursor != span.end:
        raise ValueError(f"{span.name} incomplete instruction decode ending at {cursor:08X}")
    if tuple(insn.address for insn in insns) != span.addresses:
        raise ValueError(f"{span.name} unexpected instruction address set")


def extract_code_page(pe: pefile.PE) -> bytes:
    _check_pe_bounds(pe)

    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    decoder.detail = True

    page = bytearray([0xCC] * PAGE)
    seen_branches: set[int] = set()
    for span in SUPPORTED_SPANS:
        if span.start < ENTRY or span.end > STOP or span.start >= span.end:
            raise ValueError(f"{span.name} outside supported routine bounds")
        if not (span.end <= LOG_SKIP_START or span.start >= LOG_SKIP_END):
            raise ValueError(f"{span.name} overlaps excluded log block")
        if (span.start & ~(PAGE - 1)) != CODE_PAGE or ((span.end - 1) & ~(PAGE - 1)) != CODE_PAGE:
            raise ValueError(f"{span.name} crosses code page boundary")

        span_size = span.end - span.start
        span_bytes = pe.get_data(span.start - BASE, span_size)
        if len(span_bytes) != span_size:
            raise ValueError(f"{span.name} short code read")

        _validate_span(decoder, span, span_bytes, seen_branches)

        dst_lo = span.start - CODE_PAGE
        dst_hi = span.end - CODE_PAGE
        page[dst_lo:dst_hi] = span_bytes

    if seen_branches != set(EXPECTED_BRANCHES):
        raise ValueError("missing expected critical branch in supported spans")

    # Excluded log block 0045D53F..0045D54F stays trap-filled (0xCC) and is never decoded or executed.
    skip_lo = LOG_SKIP_START - CODE_PAGE
    skip_hi = LOG_SKIP_END - CODE_PAGE
    if page[skip_lo:skip_hi] != bytes([0xCC]) * (LOG_SKIP_END - LOG_SKIP_START):
        raise ValueError("excluded log block is not trap-filled")

    return bytes(page)


def parse_fixture(blob: bytes) -> list[tuple[int, int, int]]:
    if len(blob) < HEADER_SIZE:
        raise ValueError("truncated tick fixture header")
    magic, version, count = struct.unpack_from(HEADER_FORMAT, blob, 0)
    if magic != TAG or version != VERSION:
        raise ValueError("incompatible tick fixture tag or version")
    if count != EXPECTED_COUNT or len(blob) != HEADER_SIZE + count * RECORD_SIZE:
        raise ValueError("unexpected tick fixture count or file length")

    rows = [
        struct.unpack_from(RECORD_FORMAT, blob, offset)
        for offset in range(HEADER_SIZE, len(blob), RECORD_SIZE)
    ]
    seen_pairs = {(now, prev) for now, prev, _ in rows}
    if len(seen_pairs) != EXPECTED_COUNT:
        raise ValueError("duplicate tick fixture input")

    seen_prevs = {prev for _, prev, _ in rows}
    if seen_prevs != set(REQUIRED_PREVIOUS):
        raise ValueError("tick fixture previous bases do not match required 12 values")

    by_delta: dict[int, set[bool]] = {}
    for now, prev, _ in rows:
        delta = (now - prev) & UINT32_MAX
        by_delta.setdefault(delta, set()).add(now < prev)
    if set(by_delta) != set(REQUIRED_DELTAS):
        raise ValueError("tick fixture deltas do not match required 12 values")
    if seen_pairs != EXPECTED_PAIRS:
        raise ValueError("tick fixture inputs do not match required 12x12 Cartesian matrix")

    for delta in REQUIRED_DELTAS:
        wraps = by_delta[delta]
        if False not in wraps:
            raise ValueError(f"fixture missing unwrapped case for delta {delta}")
        if delta != 0 and True not in wraps:
            raise ValueError(f"fixture missing wrapped case for delta {delta}")
    return rows


class TickOracle:
    def __init__(self, code_page: bytes) -> None:
        self.mu = mu = Uc(UC_ARCH_X86, UC_MODE_32)
        mu.mem_map(CODE_PAGE, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.mem_write(CODE_PAGE, code_page)
        mu.mem_protect(CODE_PAGE, PAGE, UC_PROT_READ | UC_PROT_EXEC)
        mu.mem_map(PREV_PAGE, PAGE, UC_PROT_READ)
        mu.mem_write(PREV_PAGE, PAGE_GUARD)
        mu.mem_map(STACK_PAGE, PAGE, UC_PROT_READ | UC_PROT_WRITE)

        self.pcs: list[int] = []
        self.prev_reads: list[tuple[int, int]] = []
        self.stack_reads: list[tuple[int, int]] = []
        self.stack_writes: list[tuple[int, int]] = []
        mu.hook_add(UC_HOOK_CODE, self._on_code)
        mu.hook_add(
            UC_HOOK_MEM_READ, self._on_prev_read,
            begin=PREV_PAGE, end=PREV_PAGE + PAGE - 1,
        )
        mu.hook_add(
            UC_HOOK_MEM_READ, self._on_stack_read,
            begin=STACK_PAGE, end=STACK_PAGE + PAGE - 1,
        )
        mu.hook_add(
            UC_HOOK_MEM_WRITE, self._on_stack_write,
            begin=STACK_PAGE, end=STACK_PAGE + PAGE - 1,
        )

    def _on_code(self, uc, address, size, user_data) -> None:
        self.pcs.append(address)

    def _on_prev_read(self, uc, access, address, size, value, user_data) -> None:
        self.prev_reads.append((address, size))

    def _on_stack_read(self, uc, access, address, size, value, user_data) -> None:
        self.stack_reads.append((address, size))

    def _on_stack_write(self, uc, access, address, size, value, user_data) -> None:
        self.stack_writes.append((address, size))

    def evaluate(self, now: int, previous: int) -> tuple[int, str]:
        mu = self.mu
        prev_buf = bytearray(PAGE_GUARD)
        struct.pack_into("<I", prev_buf, PREV_VA - PREV_PAGE, previous)
        mu.mem_write(PREV_PAGE, bytes(prev_buf))

        stack_buf = bytearray(PAGE_GUARD)
        struct.pack_into("<I", stack_buf, NOW_SLOT - STACK_PAGE, now)
        mu.mem_write(STACK_PAGE, bytes(stack_buf))

        mu.reg_write(x86.UC_X86_REG_EAX, SENTINEL_EAX)
        mu.reg_write(x86.UC_X86_REG_EBX, SENTINEL_EBX)
        mu.reg_write(x86.UC_X86_REG_ECX, SENTINEL_ECX)
        mu.reg_write(x86.UC_X86_REG_EDX, SENTINEL_EDX)
        mu.reg_write(x86.UC_X86_REG_ESI, SENTINEL_ESI)
        mu.reg_write(x86.UC_X86_REG_EDI, SENTINEL_EDI)
        mu.reg_write(x86.UC_X86_REG_EBP, FRAME_EBP)
        mu.reg_write(x86.UC_X86_REG_ESP, FRAME_ESP)
        mu.reg_write(x86.UC_X86_REG_EFLAGS, 0x202)

        self.pcs.clear()
        self.prev_reads.clear()
        self.stack_reads.clear()
        self.stack_writes.clear()

        mu.emu_start(ENTRY, STOP, count=MAX_STEPS)

        if (mu.reg_read(x86.UC_X86_REG_EIP) != STOP
                or mu.reg_read(x86.UC_X86_REG_EBP) != FRAME_EBP
                or mu.reg_read(x86.UC_X86_REG_ESP) != FRAME_ESP):
            raise ValueError("unexpected stop EIP or stack frame state")
        if (mu.reg_read(x86.UC_X86_REG_EBX) != SENTINEL_EBX
                or mu.reg_read(x86.UC_X86_REG_ESI) != SENTINEL_ESI
                or mu.reg_read(x86.UC_X86_REG_EDI) != SENTINEL_EDI):
            raise ValueError("unexpected nonvolatile register modification")

        trace = tuple(self.pcs)
        if trace == PASS_THROUGH_TRACE:
            path = "pass_through"
            expected_writes = [(DELTA_SLOT, 4)]
        elif trace == CLAMP_TRACE:
            path = "clamp"
            expected_writes = [(DELTA_SLOT, 4), (LOG_RESULT_SLOT, 4), (DELTA_SLOT, 4)]
        else:
            raise ValueError("unexpected executed instruction path")

        if self.prev_reads != [(PREV_VA, 4)]:
            raise ValueError("expected single 4-byte read from 0070EDC0")
        if self.stack_reads != [(NOW_SLOT, 4), (DELTA_SLOT, 4), (DELTA_SLOT, 4)]:
            raise ValueError("unexpected stack read sequence")
        if self.stack_writes != expected_writes:
            raise ValueError("unexpected stack write sequence")

        eax = mu.reg_read(x86.UC_X86_REG_EAX)
        slot_val = struct.unpack("<I", mu.mem_read(DELTA_SLOT, 4))[0]
        if eax != slot_val:
            raise ValueError("EAX does not match [ebp - 8] result slot")
        if path == "clamp":
            if mu.reg_read(x86.UC_X86_REG_EDX) != 1:
                raise ValueError("clamp guard register EDX was not 1")
            struct.pack_into("<I", stack_buf, LOG_RESULT_SLOT - STACK_PAGE, 0)
        elif mu.reg_read(x86.UC_X86_REG_EDX) != SENTINEL_EDX:
            raise ValueError("pass-through unexpectedly modified EDX")

        struct.pack_into("<I", stack_buf, DELTA_SLOT - STACK_PAGE, eax)
        if bytes(mu.mem_read(STACK_PAGE, PAGE)) != bytes(stack_buf):
            raise ValueError("unexpected stack page mutation")
        if bytes(mu.mem_read(PREV_PAGE, PAGE)) != bytes(prev_buf):
            raise ValueError("unexpected previous-tick page mutation")
        return eax, path


def compare(image: Path, vectors: Path) -> None:
    pe = pefile.PE(data=load_image(image), fast_load=True)
    try:
        code_page = extract_code_page(pe)
        rows = parse_fixture(vectors.read_bytes())
        runner = TickOracle(code_page)

        pass_wrapped = 0
        pass_unwrapped = 0
        clamp_wrapped = 0
        clamp_unwrapped = 0

        for index, (now, previous, core_ticks) in enumerate(rows):
            x86_ticks, path = runner.evaluate(now, previous)
            if x86_ticks != core_ticks:
                raise ValueError(
                    f"case {index} ({path}): x86={x86_ticks} core={core_ticks}"
                )
            wrapped = now < previous
            if path == "pass_through":
                if wrapped:
                    pass_wrapped += 1
                else:
                    pass_unwrapped += 1
            else:
                if wrapped:
                    clamp_wrapped += 1
                else:
                    clamp_unwrapped += 1

        if (pass_wrapped == 0 or pass_unwrapped == 0
                or clamp_wrapped == 0 or clamp_unwrapped == 0):
            raise ValueError("incomplete branch or wrap coverage observed")

        pass_total = pass_wrapped + pass_unwrapped
        clamp_total = clamp_wrapped + clamp_unwrapped
        wrapped_total = pass_wrapped + clamp_wrapped
        unwrapped_total = pass_unwrapped + clamp_unwrapped
        grand_total = pass_total + clamp_total
        print(
            f"elapsedTicks {ENTRY:08X} "
            f"pass_through={pass_total} (wrapped={pass_wrapped}, unwrapped={pass_unwrapped}) "
            f"clamp={clamp_total} (wrapped={clamp_wrapped}, unwrapped={clamp_unwrapped}) "
            f"wrapped={wrapped_total} unwrapped={unwrapped_total} "
            f"total={grand_total}/{len(rows)} bit-exact"
        )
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
        print(f"tick parity check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
