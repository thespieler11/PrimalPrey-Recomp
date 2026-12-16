"""Compare synthetic PreyCore motion interpolation with isolated x86 slices.

This program accepts only a hash-pinned 1.0.0.1 scratch .bin. It maps only the
required decision and x87 math slices, skips tokenization and CRT conversion,
and compares raw binary32 outputs against the C++ fixture.
"""
import argparse
from dataclasses import dataclass
import math
from pathlib import Path
import struct
import sys

import capstone
from capstone import x86 as cs_x86
import pefile
from unicorn import (
    Uc, UcError, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_32, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE,
)
from unicorn import x86_const as x86

from oracle import BASE, PAGE, load_image

CODE_PAGE = 0x44E000
STOP_SENTINEL = CODE_PAGE + PAGE - 16
OBJECT = 0x1000000
OBJ_ADDR = OBJECT + 0x100
STACK = 0x1200000
EBP = STACK + 0x800
ESP = STACK + 0x400

TAG = b"PPM1"
EXPECTED_COUNT = 216
RECORD_STRUCT = struct.Struct("<8iii4s4s")
RECORD_SIZE = RECORD_STRUCT.size

OFF_OBJ = -0x130
OFF_RESULT = -0x12C
OFF_SCRATCH = -0x120
OFF_SELECTOR = -0x118
OFF_ENDPOINT_A = -0x114
OFF_ENDPOINT_B = -0x10
OBJ_FIELD_1C0 = 0x1C0
OBJ_FACTOR_1D4 = 0x1D4

BRANCH1_START, BRANCH1_END = 0x44E9DE, 0x44E9ED
BRANCH1_EQ0, BRANCH1_NE0 = 0x44E9ED, 0x44EA50
JOIN_JMP = 0x44EA4E
BRANCH2_START, BRANCH2_END = 0x44EAB4, 0x44EAC1
BRANCH2_GT18, BRANCH2_LE18 = 0x44EAC1, 0x44EB92
BRANCH3_START, BRANCH3_END = 0x44EB22, 0x44EB31
BRANCH3_EQ0, BRANCH3_NE0 = 0x44EB31, 0x44EB92
MATH_START, MATH_END = 0x44EB92, 0x44EBB3

FSTP_SITES = (
    (0x44E9A9, OFF_ENDPOINT_A),
    (0x44E9DB, OFF_ENDPOINT_B),
    (0x44EA19, OFF_ENDPOINT_A),
    (0x44EA4B, OFF_ENDPOINT_B),
    (0x44EA7C, OFF_SCRATCH),
    (0x44EAAE, OFF_SCRATCH),
    (0x44EAED, OFF_ENDPOINT_A),
    (0x44EB1F, OFF_ENDPOINT_B),
    (0x44EB5D, OFF_ENDPOINT_A),
    (0x44EB8F, OFF_ENDPOINT_B),
)

PATH_NAMES = ("pair01", "pair23", "pair45", "pair67")
GPRS = (
    x86.UC_X86_REG_EAX,
    x86.UC_X86_REG_EBX,
    x86.UC_X86_REG_ECX,
    x86.UC_X86_REG_EDX,
    x86.UC_X86_REG_ESI,
    x86.UC_X86_REG_EDI,
)
FPCW_NEAREST_EXTENDED = 0x037F
POISON = 0xA5
GUARD = bytes([POISON]) * 4


@dataclass(frozen=True)
class MotionCase:
    values: tuple[int, ...]
    selector: int
    field1c0: int
    factor_bytes: bytes
    result_bytes: bytes


@dataclass(frozen=True)
class CodeSlices:
    slices: tuple[tuple[int, bytes], ...]
    store_disps: tuple[int, ...]


def _check_mem(op, base_reg: int, disp: int, size: int = 4) -> bool:
    return (
        op.type == cs_x86.X86_OP_MEM
        and op.size == size
        and op.mem.segment == cs_x86.X86_REG_INVALID
        and op.mem.base == base_reg
        and op.mem.index == cs_x86.X86_REG_INVALID
        and op.mem.disp == disp
    )


def _check_gpr32(op) -> int:
    if (op.type != cs_x86.X86_OP_REG or op.size != 4
            or op.reg in (cs_x86.X86_REG_ESP, cs_x86.X86_REG_EBP)):
        raise ValueError("expected 32-bit scratch register operand")
    return op.reg


def _check_imm(op, value: int) -> bool:
    return op.type == cs_x86.X86_OP_IMM and op.imm == value


def extract_slices(pe) -> CodeSlices:
    if pe.FILE_HEADER.Machine != 0x14C or pe.OPTIONAL_HEADER.ImageBase != BASE:
        raise ValueError("expected x86 PE32 at 00400000")

    def read_exec(start: int, end: int) -> bytes:
        if not (CODE_PAGE <= start < end <= CODE_PAGE + PAGE):
            raise ValueError("code range outside motion page")
        section = pe.get_section_by_rva(start - BASE)
        end_section = pe.get_section_by_rva((end - 1) - BASE)
        if section is None or section is not end_section or not section.Characteristics & 0x20000000:
            raise ValueError("code range outside executable section")
        data = pe.get_data(start - BASE, end - start)
        if len(data) != end - start:
            raise ValueError("truncated executable code slice")
        return data

    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    decoder.detail = True

    def disasm_exact(start: int, end: int, expected_count: int):
        code = read_exec(start, end)
        insns = list(decoder.disasm(code, start))
        if len(insns) != expected_count or sum(i.size for i in insns) != end - start:
            raise ValueError(f"unexpected instruction count in {start:08X}..{end:08X}")
        return code, insns

    fstp_ends: dict[int, int] = {}
    store_disps: list[int] = []
    for va, expected_disp in FSTP_SITES:
        raw = read_exec(va, va + 8)
        insns = list(decoder.disasm(raw, va, count=1))
        if (len(insns) != 1 or insns[0].address != va or insns[0].mnemonic != "fstp"
                or len(insns[0].operands) != 1
                or not _check_mem(insns[0].operands[0], cs_x86.X86_REG_EBP, expected_disp)):
            raise ValueError(f"unexpected fstp destination at {va:08X}")
        fstp_ends[va] = va + insns[0].size
        store_disps.append(insns[0].operands[0].mem.disp)

    if (fstp_ends[0x44E9DB] != BRANCH1_START
            or fstp_ends[0x44EA4B] != JOIN_JMP
            or fstp_ends[0x44EAAE] != BRANCH2_START
            or fstp_ends[0x44EB1F] != BRANCH3_START
            or fstp_ends[0x44EB8F] != MATH_START):
        raise ValueError("unexpected fstp junction address")

    join_insns = list(decoder.disasm(read_exec(JOIN_JMP, JOIN_JMP + 4), JOIN_JMP, count=1))
    if (len(join_insns) != 1 or join_insns[0].mnemonic != "jmp"
            or len(join_insns[0].operands) != 1
            or not _check_imm(join_insns[0].operands[0], BRANCH2_START)):
        raise ValueError("unexpected branch join jump")

    code1, insns1 = disasm_exact(BRANCH1_START, BRANCH1_END, 3)
    reg1 = _check_gpr32(insns1[0].operands[0]) if insns1[0].mnemonic == "mov" and len(insns1[0].operands) == 2 else None
    if (reg1 is None
            or not _check_mem(insns1[0].operands[1], cs_x86.X86_REG_EBP, OFF_OBJ)
            or insns1[1].mnemonic != "cmp" or len(insns1[1].operands) != 2
            or not _check_mem(insns1[1].operands[0], reg1, OBJ_FIELD_1C0)
            or not _check_imm(insns1[1].operands[1], 0)
            or insns1[2].address != 0x44E9EB or insns1[2].mnemonic != "jne"
            or len(insns1[2].operands) != 1 or not _check_imm(insns1[2].operands[0], BRANCH1_NE0)):
        raise ValueError("unexpected first decision slice")

    code2, insns2 = disasm_exact(BRANCH2_START, BRANCH2_END, 2)
    if (insns2[0].mnemonic != "cmp" or len(insns2[0].operands) != 2
            or not _check_mem(insns2[0].operands[0], cs_x86.X86_REG_EBP, OFF_SELECTOR)
            or not _check_imm(insns2[0].operands[1], 18)
            or insns2[1].address != 0x44EABB or insns2[1].mnemonic != "jle"
            or len(insns2[1].operands) != 1 or not _check_imm(insns2[1].operands[0], BRANCH2_LE18)):
        raise ValueError("unexpected threshold decision slice")

    code3, insns3 = disasm_exact(BRANCH3_START, BRANCH3_END, 3)
    reg3 = _check_gpr32(insns3[0].operands[0]) if insns3[0].mnemonic == "mov" and len(insns3[0].operands) == 2 else None
    if (reg3 is None
            or not _check_mem(insns3[0].operands[1], cs_x86.X86_REG_EBP, OFF_OBJ)
            or insns3[1].mnemonic != "cmp" or len(insns3[1].operands) != 2
            or not _check_mem(insns3[1].operands[0], reg3, OBJ_FIELD_1C0)
            or not _check_imm(insns3[1].operands[1], 0)
            or insns3[2].address != 0x44EB2F or insns3[2].mnemonic != "jne"
            or len(insns3[2].operands) != 1 or not _check_imm(insns3[2].operands[0], BRANCH3_NE0)):
        raise ValueError("unexpected third decision slice")

    code4, insns4 = disasm_exact(MATH_START, MATH_END, 6)
    reg4 = _check_gpr32(insns4[2].operands[0]) if insns4[2].mnemonic == "mov" and len(insns4[2].operands) == 2 else None
    if (insns4[0].mnemonic != "fld" or len(insns4[0].operands) != 1
            or not _check_mem(insns4[0].operands[0], cs_x86.X86_REG_EBP, OFF_ENDPOINT_B)
            or insns4[1].mnemonic != "fsub" or len(insns4[1].operands) != 1
            or not _check_mem(insns4[1].operands[0], cs_x86.X86_REG_EBP, OFF_ENDPOINT_A)
            or reg4 is None or not _check_mem(insns4[2].operands[1], cs_x86.X86_REG_EBP, OFF_OBJ)
            or insns4[3].mnemonic != "fmul" or len(insns4[3].operands) != 1
            or not _check_mem(insns4[3].operands[0], reg4, OBJ_FACTOR_1D4)
            or insns4[4].mnemonic != "fadd" or len(insns4[4].operands) != 1
            or not _check_mem(insns4[4].operands[0], cs_x86.X86_REG_EBP, OFF_ENDPOINT_A)
            or insns4[5].mnemonic != "fstp" or len(insns4[5].operands) != 1
            or not _check_mem(insns4[5].operands[0], cs_x86.X86_REG_EBP, OFF_RESULT)):
        raise ValueError("unexpected x87 interpolation slice")

    return CodeSlices(
        slices=(
            (BRANCH1_START, code1),
            (BRANCH2_START, code2),
            (BRANCH3_START, code3),
            (MATH_START, code4),
        ),
        store_disps=tuple(store_disps),
    )


def records(blob: bytes) -> list[MotionCase]:
    if len(blob) < 8 or blob[:4] != TAG:
        raise ValueError("missing or incompatible motion fixture tag")
    count = struct.unpack_from("<I", blob, 4)[0]
    if count != EXPECTED_COUNT or len(blob) != 8 + count * RECORD_SIZE:
        raise ValueError("unexpected motion fixture record count or size")

    cases: list[MotionCase] = []
    seen_inputs = set()
    lists = set()
    selectors = set()
    fields = set()
    factors = set()
    has_asc = has_desc = has_eq = False

    for offset in range(8, len(blob), RECORD_SIZE):
        *vals, selector, field1c0, factor_bytes, result_bytes = RECORD_STRUCT.unpack_from(blob, offset)
        values = tuple(vals)
        key = (values, selector, field1c0, factor_bytes)
        if key in seen_inputs:
            raise ValueError("duplicate motion fixture input")
        seen_inputs.add(key)

        factor = struct.unpack("<f", factor_bytes)[0]
        if not math.isfinite(factor):
            raise ValueError("non-finite factor in motion fixture")

        lists.add(values)
        selectors.add(selector)
        fields.add(field1c0)
        factors.add(factor)
        for pair in range(0, 8, 2):
            if values[pair] < values[pair + 1]:
                has_asc = True
            elif values[pair] > values[pair + 1]:
                has_desc = True
            else:
                has_eq = True

        cases.append(MotionCase(values, selector, field1c0, factor_bytes, result_bytes))

    if len(lists) < 3 or not (has_asc and has_desc and has_eq):
        raise ValueError("insufficient list diversity in motion fixture")
    if not (any(s < 0 for s in selectors) and 18 in selectors and any(s > 18 for s in selectors)):
        raise ValueError("missing selector boundary coverage in motion fixture")
    if not (any(f < 0 for f in fields) and 0 in fields and any(f > 0 for f in fields)):
        raise ValueError("missing +1C0 sign/zero coverage in motion fixture")
    if (len(factors) < 8 or 0.0 not in factors or 1.0 not in factors
            or not any(f < 0.0 for f in factors)
            or not any(0.0 < f < 1.0 for f in factors)
            or not any(f > 1.0 for f in factors)):
        raise ValueError("insufficient factor coverage in motion fixture")

    return cases


class MotionOracle:
    def __init__(self, verified: CodeSlices):
        self.store_disps = verified.store_disps
        self.mu = mu = Uc(UC_ARCH_X86, UC_MODE_32)
        mu.mem_map(CODE_PAGE, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.mem_write(CODE_PAGE, bytes([0xCC]) * PAGE)
        for va, code in verified.slices:
            mu.mem_write(va, code)
        mu.mem_protect(CODE_PAGE, PAGE, UC_PROT_READ | UC_PROT_EXEC)
        mu.mem_map(OBJECT, PAGE, UC_PROT_READ)
        mu.mem_map(STACK, PAGE, UC_PROT_READ | UC_PROT_WRITE)
        mu.reg_write(x86.UC_X86_REG_CR0, mu.reg_read(x86.UC_X86_REG_CR0) & ~0xC)

    def _reset_cpu(self) -> None:
        mu = self.mu
        for reg in GPRS:
            mu.reg_write(reg, 0)
        mu.reg_write(x86.UC_X86_REG_EBP, EBP)
        mu.reg_write(x86.UC_X86_REG_ESP, ESP)
        mu.reg_write(x86.UC_X86_REG_EFLAGS, 0x202)

    def _store_token(self, site_index: int, value: int) -> None:
        addr = EBP + self.store_disps[site_index]
        self.mu.mem_write(addr, struct.pack("<f", value))

    def _run_branch(
        self,
        start: int,
        end: int,
        count: int,
        successors: tuple[int, int],
    ) -> int:
        self._reset_cpu()
        executed = 0
        stopped_at = None
        unexpected_addr = None

        def on_code(uc, address: int, _size: int, _user_data) -> None:
            nonlocal executed, stopped_at, unexpected_addr
            if stopped_at is not None or unexpected_addr is not None:
                unexpected_addr = address
                uc.emu_stop()
                return
            if address in successors:
                stopped_at = address
                uc.emu_stop()
                return
            if not (start <= address < end) or executed >= count:
                unexpected_addr = address
                uc.emu_stop()
                return
            executed += 1

        hook = self.mu.hook_add(UC_HOOK_CODE, on_code)
        try:
            self.mu.emu_start(start, STOP_SENTINEL)
        except UcError as error:
            eip = self.mu.reg_read(x86.UC_X86_REG_EIP)
            raise ValueError(
                f"emulation error in slice {start:08X}..{end:08X} at {eip:08X} "
                f"(executed={executed}/{count}): {error}"
            ) from error
        finally:
            self.mu.hook_del(hook)

        eip = self.mu.reg_read(x86.UC_X86_REG_EIP)
        if unexpected_addr is not None:
            raise ValueError(
                f"unexpected instruction {unexpected_addr:08X} in slice {start:08X}..{end:08X} "
                f"(executed={executed}/{count}, eip={eip:08X})"
            )
        if executed != count:
            raise ValueError(
                f"unexpected instruction count in slice {start:08X}..{end:08X}: "
                f"executed {executed}, expected {count} (eip={eip:08X})"
            )
        if stopped_at is None or eip != stopped_at or eip not in successors:
            raise ValueError(
                f"unexpected stop address after slice {start:08X}..{end:08X}: {eip:08X}"
            )
        if (self.mu.reg_read(x86.UC_X86_REG_EBP) != EBP
                or self.mu.reg_read(x86.UC_X86_REG_ESP) != ESP):
            raise ValueError(f"stack register altered in slice {start:08X}")
        return eip

    def evaluate(self, case: MotionCase) -> tuple[str, bytes]:
        mu = self.mu
        mu.mem_write(STACK, bytes([POISON]) * PAGE)
        mu.mem_write(OBJECT, bytes([POISON]) * PAGE)
        mu.mem_write(EBP + OFF_OBJ, struct.pack("<I", OBJ_ADDR))
        mu.mem_write(EBP + OFF_SELECTOR, struct.pack("<i", case.selector))
        mu.mem_write(OBJ_ADDR + OBJ_FIELD_1C0, struct.pack("<i", case.field1c0))
        mu.mem_write(OBJ_ADDR + OBJ_FACTOR_1D4, case.factor_bytes)

        # Initial tokens 0 and 1 already converted to binary32 locals.
        self._store_token(0, case.values[0])
        self._store_token(1, case.values[1])

        eip1 = self._run_branch(BRANCH1_START, BRANCH1_END, 3, (BRANCH1_EQ0, BRANCH1_NE0))
        if eip1 == BRANCH1_EQ0:
            self._store_token(2, case.values[2])
            self._store_token(3, case.values[3])
            first_zero = True
        elif eip1 == BRANCH1_NE0:
            self._store_token(4, case.values[2])
            self._store_token(5, case.values[3])
            first_zero = False
        else:
            raise ValueError(f"unknown target after {BRANCH1_START:08X}: {eip1:08X}")

        eip2 = self._run_branch(BRANCH2_START, BRANCH2_END, 2, (BRANCH2_GT18, BRANCH2_LE18))
        if eip2 == BRANCH2_LE18:
            path = "pair23" if first_zero else "pair01"
        elif eip2 == BRANCH2_GT18:
            self._store_token(6, case.values[4])
            self._store_token(7, case.values[5])
            eip3 = self._run_branch(BRANCH3_START, BRANCH3_END, 3, (BRANCH3_EQ0, BRANCH3_NE0))
            if eip3 == BRANCH3_EQ0:
                if not first_zero:
                    raise ValueError("inconsistent +1C0 decision between branches")
                self._store_token(8, case.values[6])
                self._store_token(9, case.values[7])
                path = "pair67"
            elif eip3 == BRANCH3_NE0:
                if first_zero:
                    raise ValueError("inconsistent +1C0 decision between branches")
                path = "pair45"
            else:
                raise ValueError(f"unknown target after {BRANCH3_START:08X}: {eip3:08X}")
        else:
            raise ValueError(f"unknown target after {BRANCH2_START:08X}: {eip2:08X}")

        if bytes(mu.mem_read(EBP + OFF_RESULT, 4)) != GUARD:
            raise ValueError("result slot overwritten before math slice")

        self._reset_cpu()
        mu.reg_write(x86.UC_X86_REG_FPCW, FPCW_NEAREST_EXTENDED)
        mu.reg_write(x86.UC_X86_REG_FPSW, 0)
        mu.reg_write(x86.UC_X86_REG_FPTAG, 0xFFFF)
        mu.emu_start(MATH_START, MATH_END, count=16)

        if (mu.reg_read(x86.UC_X86_REG_EIP) != MATH_END
                or mu.reg_read(x86.UC_X86_REG_EBP) != EBP
                or mu.reg_read(x86.UC_X86_REG_ESP) != ESP):
            raise ValueError("unexpected end state after x87 slice")
        fpsw = mu.reg_read(x86.UC_X86_REG_FPSW)
        if (fpsw & 0x3800) != 0 or (fpsw & 0x41) != 0:
            raise ValueError(f"unclean x87 status word: {fpsw:04X}")
        if (bytes(mu.mem_read(EBP + OFF_RESULT - 8, 4)) != GUARD
                or bytes(mu.mem_read(EBP + OFF_RESULT + 4, 4)) != GUARD):
            raise ValueError("adjacent stack guard altered by x87 slice")

        return path, bytes(mu.mem_read(EBP + OFF_RESULT, 4))


def compare(image: Path, vectors: Path) -> None:
    pe = pefile.PE(data=load_image(image), fast_load=True)
    try:
        verified = extract_slices(pe)
    finally:
        pe.close()

    cases = records(vectors.read_bytes())
    runner = MotionOracle(verified)
    branch_counts = {name: 0 for name in PATH_NAMES}

    for index, case in enumerate(cases):
        path, expected = runner.evaluate(case)
        branch_counts[path] += 1
        if expected != case.result_bytes:
            raise ValueError(
                f"case {index} ({path}) sel={case.selector} field={case.field1c0} "
                f"factor={case.factor_bytes.hex()}: x87={expected.hex()} core={case.result_bytes.hex()}"
            )

    if any(branch_counts[name] == 0 for name in PATH_NAMES):
        raise ValueError(f"not all four motion paths covered: {branch_counts}")

    counts_text = " ".join(f"{name}={branch_counts[name]}" for name in PATH_NAMES)
    print(f"motion slices {BRANCH1_START:08X} {BRANCH2_START:08X} {BRANCH3_START:08X} {MATH_START:08X}..{MATH_END:08X}")
    print(f"motion branches {counts_text}")
    print(f"motion parity {MATH_START:08X} {len(cases)}/{len(cases)} bit-exact")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--vectors", type=Path, required=True)
    args = parser.parse_args()
    try:
        compare(args.image, args.vectors)
    except (OSError, ValueError, UcError, pefile.PEFormatError, struct.error) as error:
        print(f"motion parity check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
