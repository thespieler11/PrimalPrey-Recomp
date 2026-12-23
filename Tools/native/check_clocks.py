"""Offline static consistency check for register-based clock and RNG candidates.

Reads only a hash-pinned 1.0.0.1 scratch .bin and the fixed Docs/native/CLOCK-RNG.csv
relative to this script. Performs static PE inspection and Capstone x86-32 decoding
only: no OS loader, emulation, injection, patching, file writes, or disassembly output.

Explicit scope and limitations:
- Traces only bounded direct branches within each fixed window from Export-NativeClocks.ps1.
- Never follows call targets; assumes calls return and preserve Win32 x86 ABI nonvolatile
  registers (ebx, ebp, esi, edi) while clobbering volatile registers (eax, ecx, edx, esp).
- Does not follow indirect jumps or branches leaving a fixed window, does not track stack
  spills/reloads (pop into the tracked register counts as a redefinition), and does not
  claim dynamic execution or generalized whole-function control-flow completeness.
- Treats exact 32-bit identity no-ops (mov r32, r32 and lea r32, [r32+0]) as preserving
  the register; all other writes (including subregister writes and conditional cmovcc)
  redefine it.
- Returns exit code 0 only when input validation passes and every candidate site is
  corroborated as an intact-register call; returns 1 for malformed data or any ambiguous,
  redefined, or unresolved site.
"""
from __future__ import annotations

import argparse
from collections import deque
import csv
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import sys
from typing import Callable, Iterable, Mapping, Optional, Sequence

import capstone
from capstone import x86 as cs_x86
import pefile

BASE = 0x400000
IMAGE_SIZE = 2240597
BUILD_SHA256 = "4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278"
IMAGE_FILE_MACHINE_I386 = 0x14C
PE32_MAGIC = 0x10B
IMAGE_SCN_MEM_EXECUTE = 0x20000000
MAX_X86_INSN_LEN = 15

DEFAULT_CSV_PATH = Path(__file__).resolve().parents[2] / "Docs" / "native" / "CLOCK-RNG.csv"

EXPECTED_IAT: Mapping[str, int] = {
    "GetTickCount": 0x005C0084,
    "rand": 0x005C07B0,
}
EXPECTED_LOAD_COUNT = 11
EXPECTED_CANDIDATE_COUNT = 26

# Fixed exclusive upper bounds copied from Tools/native/Export-NativeClocks.ps1.
WINDOWS: Mapping[int, int] = {
    0x4F6D5E: 0x4F6E19,
    0x4F6E19: 0x4F7037,
    0x5263EB: 0x526557,
    0x569E03: 0x569EAA,
    0x569EAA: 0x569F08,
    0x56DB56: 0x56DB8B,
    0x56DF79: 0x56E1F1,
    0x56EBB4: 0x56EBE6,
    0x56EBF4: 0x56EC26,
    0x56EC2B: 0x56EC54,
    0x589137: 0x58919B,
}

CSV_COLUMNS = ("source", "site_va", "kind", "iat_va", "load_va", "register", "confidence")
VALID_CSV_KINDS = frozenset(
    {"IAT call", "IAT jump", "IAT load", "register candidate", "CPU counter"}
)

GPR32_NAMES = frozenset({"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"})
ABI_NONVOLATILE_REGS = frozenset({"ebx", "ebp", "esi", "edi"})

REG_ALIASES: Mapping[str, str] = {
    "eax": "eax", "ax": "eax", "al": "eax", "ah": "eax",
    "ecx": "ecx", "cx": "ecx", "cl": "ecx", "ch": "ecx",
    "edx": "edx", "dx": "edx", "dl": "edx", "dh": "edx",
    "ebx": "ebx", "bx": "ebx", "bl": "ebx", "bh": "ebx",
    "esp": "esp", "sp": "esp", "spl": "esp",
    "ebp": "ebp", "bp": "ebp", "bpl": "ebp",
    "esi": "esi", "si": "esi", "sil": "esi",
    "edi": "edi", "di": "edi", "dil": "edi",
}

CAPSTONE_REG_NAMES: Mapping[int, str] = {
    cs_x86.X86_REG_EAX: "eax", cs_x86.X86_REG_AX: "ax",
    cs_x86.X86_REG_AL: "al", cs_x86.X86_REG_AH: "ah",
    cs_x86.X86_REG_ECX: "ecx", cs_x86.X86_REG_CX: "cx",
    cs_x86.X86_REG_CL: "cl", cs_x86.X86_REG_CH: "ch",
    cs_x86.X86_REG_EDX: "edx", cs_x86.X86_REG_DX: "dx",
    cs_x86.X86_REG_DL: "dl", cs_x86.X86_REG_DH: "dh",
    cs_x86.X86_REG_EBX: "ebx", cs_x86.X86_REG_BX: "bx",
    cs_x86.X86_REG_BL: "bl", cs_x86.X86_REG_BH: "bh",
    cs_x86.X86_REG_ESP: "esp", cs_x86.X86_REG_SP: "sp",
    cs_x86.X86_REG_EBP: "ebp", cs_x86.X86_REG_BP: "bp",
    cs_x86.X86_REG_ESI: "esi", cs_x86.X86_REG_SI: "si",
    cs_x86.X86_REG_EDI: "edi", cs_x86.X86_REG_DI: "di",
}

CONDITIONAL_BRANCHES = frozenset({
    "jo", "jno", "jb", "jnae", "jc", "jnb", "jae", "jnc",
    "je", "jz", "jne", "jnz", "jbe", "jna", "jnbe", "ja",
    "js", "jns", "jp", "jpe", "jnp", "jpo", "jl", "jnge",
    "jnl", "jge", "jle", "jng", "jnle", "jg",
    "jcxz", "jecxz", "jrcxz",
    "loop", "loope", "loopz", "loopne", "loopnz",
})

TERMINAL_MNEMONICS = frozenset({
    "ret", "retn", "retf", "retfq",
    "iret", "iretd", "iretq",
    "hlt", "ud2", "ud0", "ud1",
    "int3", "int1", "icebp",
})

REP_PREFIXES = frozenset({"rep", "repe", "repz", "repne", "repnz"})

STRING_OP_WRITES: Mapping[str, tuple[str, ...]] = {
    "movsb": ("esi", "edi"),
    "movsw": ("esi", "edi"),
    "movsd": ("esi", "edi"),
    "cmpsb": ("esi", "edi"),
    "cmpsw": ("esi", "edi"),
    "cmpsd": ("esi", "edi"),
    "stosb": ("edi",),
    "stosw": ("edi",),
    "stosd": ("edi",),
    "scasb": ("edi",),
    "scasw": ("edi",),
    "scasd": ("edi",),
    "lodsb": ("eax", "esi"),
    "lodsw": ("eax", "esi"),
    "lodsd": ("eax", "esi"),
    "insb": ("edi",),
    "insw": ("edi",),
    "insd": ("edi",),
    "outsb": ("esi",),
    "outsw": ("esi",),
    "outsd": ("esi",),
}

CATEGORY_INTACT = "intact"
CATEGORY_AMBIGUOUS = "ambiguous"
CATEGORY_REDEFINED = "redefined"
CATEGORY_UNRESOLVED = "unresolved"
CATEGORIES = (CATEGORY_INTACT, CATEGORY_AMBIGUOUS, CATEGORY_REDEFINED, CATEGORY_UNRESOLVED)


@dataclass(frozen=True)
class LoadSite:
    source: str
    site_va: int
    iat_va: int
    register: str


@dataclass(frozen=True)
class CandidateSite:
    source: str
    site_va: int
    iat_va: int
    load_va: int
    register: str


@dataclass(frozen=True)
class Instruction:
    va: int
    size: int
    kind: str  # "seq", "call", "jmp", "jcc", "exit", "unresolved_branch"
    target: Optional[int] = None
    writes: frozenset[str] = frozenset()
    call_reg: Optional[str] = None
    iat_load: Optional[tuple[str, int]] = None


@dataclass(frozen=True)
class SiteResult:
    site_va: int
    source: str
    category: str


def canonical_reg(name: str) -> Optional[str]:
    return REG_ALIASES.get(name.lower())


def canonical_writes(names: Iterable[str]) -> frozenset[str]:
    result: set[str] = set()
    for name in names:
        parent = canonical_reg(name)
        if parent is not None:
            result.add(parent)
    return frozenset(result)


def parse_va(text: str) -> int:
    if len(text) != 8 or any(ch not in "0123456789abcdefABCDEF" for ch in text):
        raise ValueError(f"malformed 32-bit hex VA: {text!r}")
    return int(text, 16)


def verify_image_bytes(data: bytes) -> bytes:
    if len(data) != IMAGE_SIZE:
        raise ValueError("expected a private 1.0.0.1 scratch .bin")
    if sha256(data).hexdigest() != BUILD_SHA256:
        raise ValueError("scratch image hash mismatch")
    return data


def load_image(path: Path) -> bytes:
    if path.suffix.lower() != ".bin" or not path.is_file() or path.stat().st_size != IMAGE_SIZE:
        raise ValueError("expected a private 1.0.0.1 scratch .bin")
    return verify_image_bytes(path.read_bytes())


def verify_pe_header(pe) -> None:
    if (
        pe.FILE_HEADER.Machine != IMAGE_FILE_MACHINE_I386
        or pe.OPTIONAL_HEADER.Magic != PE32_MAGIC
        or pe.OPTIONAL_HEADER.ImageBase != BASE
    ):
        raise ValueError("expected x86 PE32 at 00400000")


def verify_iat_slots(pe, expected: Mapping[str, int] = EXPECTED_IAT) -> None:
    entries = getattr(pe, "DIRECTORY_ENTRY_IMPORT", None)
    if not entries:
        raise ValueError("missing PE import directory")
    expected_by_va = {va: name for name, va in expected.items()}
    found: dict[int, str] = {}
    for desc in entries:
        for imp in getattr(desc, "imports", ()):
            va = getattr(imp, "address", None)
            if va not in expected_by_va:
                continue
            if getattr(imp, "import_by_ordinal", False) or imp.name is None:
                raise ValueError(f"ordinal or unnamed import at {va:08X}")
            raw_name = imp.name
            name = (
                raw_name.decode("ascii", errors="strict")
                if isinstance(raw_name, bytes)
                else str(raw_name)
            )
            if va in found and found[va] != name:
                raise ValueError(f"conflicting import names at {va:08X}")
            found[va] = name
    for expected_name, va in expected.items():
        if found.get(va) != expected_name:
            raise ValueError(f"IAT slot {va:08X} does not match {expected_name}")


def read_window_code(pe, start_va: int, end_va: int) -> bytes:
    if start_va < BASE or end_va <= start_va:
        raise ValueError(f"invalid window bounds {start_va:08X}..{end_va:08X}")
    start_rva = start_va - BASE
    end_rva = end_va - BASE
    section = pe.get_section_by_rva(start_rva)
    if section is None or not (section.Characteristics & IMAGE_SCN_MEM_EXECUTE):
        raise ValueError(f"window {start_va:08X} outside executable section")
    end_section = pe.get_section_by_rva(end_rva - 1)
    if end_section is not section:
        raise ValueError(f"window {start_va:08X}..{end_va:08X} crosses section boundary")
    if end_rva > section.VirtualAddress + section.SizeOfRawData:
        raise ValueError(f"window {start_va:08X}..{end_va:08X} exceeds initialized section data")
    length = end_va - start_va
    code = pe.get_data(start_rva, length)
    if len(code) != length:
        raise ValueError(f"short read for window {start_va:08X}..{end_va:08X}")
    return code


def parse_clock_csv(
    lines: Iterable[str],
    expected_iat: Mapping[str, int] = EXPECTED_IAT,
    windows: Mapping[int, int] = WINDOWS,
    expected_loads: int = EXPECTED_LOAD_COUNT,
    expected_candidates: int = EXPECTED_CANDIDATE_COUNT,
) -> tuple[dict[int, LoadSite], list[CandidateSite]]:
    reader = csv.DictReader(lines)
    if reader.fieldnames is None or tuple(reader.fieldnames) != CSV_COLUMNS:
        raise ValueError("malformed CLOCK-RNG.csv header")

    seen_vas: set[int] = set()
    loads: dict[int, LoadSite] = {}
    candidates: list[CandidateSite] = []

    for row in reader:
        if None in row or any(val is None for val in row.values()):
            raise ValueError("malformed CLOCK-RNG.csv row width")
        source = row["source"]
        kind = row["kind"]
        if kind not in VALID_CSV_KINDS:
            raise ValueError(f"unexpected CSV kind: {kind!r}")

        site_va = parse_va(row["site_va"])
        if site_va in seen_vas:
            raise ValueError(f"duplicate site_va {site_va:08X} in CSV")
        seen_vas.add(site_va)

        iat_text = row["iat_va"]
        load_text = row["load_va"]
        reg = row["register"]
        iat_va = parse_va(iat_text) if iat_text else None
        load_va = parse_va(load_text) if load_text else None

        if kind == "IAT load":
            if source not in expected_iat:
                raise ValueError(f"unexpected IAT load source: {source!r}")
            if iat_va != expected_iat[source]:
                raise ValueError(f"IAT load slot mismatch at {site_va:08X}")
            if load_va is not None:
                raise ValueError(f"IAT load at {site_va:08X} must not specify load_va")
            if reg not in GPR32_NAMES:
                raise ValueError(f"invalid register on IAT load at {site_va:08X}")
            if site_va not in windows:
                raise ValueError(f"untracked IAT load window at {site_va:08X}")
            loads[site_va] = LoadSite(source=source, site_va=site_va, iat_va=iat_va, register=reg)
        elif kind == "register candidate":
            if source not in expected_iat:
                raise ValueError(f"unexpected register candidate source: {source!r}")
            if iat_va != expected_iat[source]:
                raise ValueError(f"register candidate slot mismatch at {site_va:08X}")
            if load_va is None:
                raise ValueError(f"register candidate at {site_va:08X} missing load_va")
            if reg not in GPR32_NAMES:
                raise ValueError(f"invalid register on candidate at {site_va:08X}")
            candidates.append(
                CandidateSite(
                    source=source,
                    site_va=site_va,
                    iat_va=iat_va,
                    load_va=load_va,
                    register=reg,
                )
            )

    if len(loads) != expected_loads or set(loads) != set(windows):
        raise ValueError(f"expected {expected_loads} IAT loads matching fixed windows")
    if {load.source for load in loads.values()} != set(expected_iat):
        raise ValueError("expected IAT loads for every tracked import source")
    if {c.load_va for c in candidates} != set(loads):
        raise ValueError("expected a candidate for every tracked load")
    if len(candidates) != expected_candidates:
        raise ValueError(f"expected {expected_candidates} register candidates, found {len(candidates)}")

    for cand in candidates:
        load = loads.get(cand.load_va)
        if load is None:
            raise ValueError(f"candidate {cand.site_va:08X} references unknown load {cand.load_va:08X}")
        if (
            cand.source != load.source
            or cand.iat_va != load.iat_va
            or cand.register != load.register
        ):
            raise ValueError(f"candidate {cand.site_va:08X} metadata disagrees with load {load.site_va:08X}")
        if not (load.site_va < cand.site_va < windows[load.site_va]):
            raise ValueError(f"candidate {cand.site_va:08X} outside window for load {load.site_va:08X}")

    return loads, sorted(candidates, key=lambda c: c.site_va)


def load_clock_csv(path: Path = DEFAULT_CSV_PATH) -> tuple[dict[int, LoadSite], list[CandidateSite]]:
    with path.open("r", encoding="utf-8-sig", newline="") as handle:
        return parse_clock_csv(handle)


def _is_identity_nop(base: str, ops: Sequence) -> bool:
    if len(ops) != 2 or ops[0].type != cs_x86.X86_OP_REG or ops[0].size != 4:
        return False
    dst = ops[0].reg
    dst_name = CAPSTONE_REG_NAMES.get(dst)
    if dst_name not in GPR32_NAMES:
        return False
    if base == "mov" and ops[1].type == cs_x86.X86_OP_REG and ops[1].size == 4:
        return ops[1].reg == dst
    if base == "lea" and ops[1].type == cs_x86.X86_OP_MEM:
        mem = ops[1].mem
        if mem.disp != 0:
            return False
        if mem.base == dst and mem.index == cs_x86.X86_REG_INVALID:
            return True
        if mem.base == cs_x86.X86_REG_INVALID and mem.index == dst and mem.scale == 1:
            return True
    return False


def _implicit_writes(base: str, prefixes: set[str], ops: Sequence, insn) -> set[str]:
    extra: set[str] = set()
    if base in ("popa", "popad", "popal", "popaw"):
        extra.update(GPR32_NAMES)
    elif base in ("enter", "leave"):
        extra.update(("ebp", "esp"))
    elif base in (
        "push", "pop", "pushf", "pushfd", "pushfw", "popf", "popfd", "popfw",
        "pusha", "pushad", "pushal", "pushaw",
    ):
        extra.add("esp")
    elif base == "cpuid":
        extra.update(("eax", "ebx", "ecx", "edx"))
    elif base in ("rdtsc", "rdpmc", "rdmsr", "cmpxchg8b"):
        extra.update(("eax", "edx"))
    elif base == "rdtscp":
        extra.update(("eax", "ecx", "edx"))
    elif base in ("mul", "div", "idiv") or (base == "imul" and len(ops) == 1):
        if ops and ops[0].size == 1:
            extra.add("eax")
        else:
            extra.update(("eax", "edx"))
    elif base in (
        "cbw", "cwde", "daa", "das", "aaa", "aas", "aam", "aad",
        "lahf", "xlat", "xlatb", "salc", "setalc", "cmpxchg",
    ):
        extra.add("eax")
    elif base in ("cwd", "cdq"):
        extra.add("edx")
    elif base in ("loop", "loope", "loopz", "loopne", "loopnz"):
        extra.add("ecx")
    elif base in ("xchg", "xadd"):
        for op in ops:
            if op.type == cs_x86.X86_OP_REG:
                name = CAPSTONE_REG_NAMES.get(op.reg)
                if name is not None:
                    extra.add(name)
    elif base in STRING_OP_WRITES:
        # String movsd/cmpsd have no register operands; SSE2 movsd/cmpsd have XMM operands.
        if not any(op.type == cs_x86.X86_OP_REG for op in ops):
            extra.update(STRING_OP_WRITES[base])
            raw_prefix = getattr(insn, "prefix", ())
            has_rep = bool(prefixes & REP_PREFIXES) or (
                len(raw_prefix) > 0 and raw_prefix[0] in (0xF2, 0xF3)
            )
            if has_rep:
                extra.add("ecx")
    return extra


def decode_capstone_insn(insn) -> Instruction:
    parts = insn.mnemonic.lower().split()
    if not parts:
        raise ValueError(f"empty instruction mnemonic at {insn.address:08X}")
    prefixes = set(parts[:-1])
    base = parts[-1]
    ops = insn.operands
    groups = set(insn.groups)

    kind = "seq"
    target: Optional[int] = None
    call_reg: Optional[str] = None
    iat_load: Optional[tuple[str, int]] = None

    if base == "call":
        kind = "call"
        if (
            not prefixes
            and len(ops) == 1
            and ops[0].type == cs_x86.X86_OP_REG
            and ops[0].size == 4
        ):
            reg_name = CAPSTONE_REG_NAMES.get(ops[0].reg)
            if reg_name in GPR32_NAMES:
                call_reg = reg_name
    elif base == "jmp":
        if len(ops) == 1 and ops[0].type == cs_x86.X86_OP_IMM:
            kind = "jmp"
            target = ops[0].imm & 0xFFFFFFFF
        else:
            kind = "unresolved_branch"
    elif base in CONDITIONAL_BRANCHES:
        if len(ops) == 1 and ops[0].type == cs_x86.X86_OP_IMM:
            kind = "jcc"
            target = ops[0].imm & 0xFFFFFFFF
        else:
            kind = "unresolved_branch"
    elif (
        base in TERMINAL_MNEMONICS
        or base == "int"
        or cs_x86.X86_GRP_RET in groups
        or cs_x86.X86_GRP_IRET in groups
    ):
        kind = "exit"
    elif base in ("lcall", "ljmp") or cs_x86.X86_GRP_JUMP in groups:
        kind = "unresolved_branch"
    elif cs_x86.X86_GRP_CALL in groups:
        kind = "call"

    if (
        base == "mov"
        and not prefixes
        and len(ops) == 2
        and ops[0].type == cs_x86.X86_OP_REG
        and ops[0].size == 4
        and ops[1].type == cs_x86.X86_OP_MEM
        and ops[1].size == 4
    ):
        dst_name = CAPSTONE_REG_NAMES.get(ops[0].reg)
        mem = ops[1].mem
        if (
            dst_name in GPR32_NAMES
            and mem.segment in (cs_x86.X86_REG_INVALID, cs_x86.X86_REG_DS)
            and mem.base == cs_x86.X86_REG_INVALID
            and mem.index == cs_x86.X86_REG_INVALID
        ):
            iat_load = (dst_name, mem.disp & 0xFFFFFFFF)

    writes: set[str] = set()
    if not _is_identity_nop(base, ops):
        _, regs_write = insn.regs_access()
        for reg_id in regs_write:
            name = CAPSTONE_REG_NAMES.get(reg_id)
            if name is not None:
                writes.add(name)
        for op in ops:
            if op.type == cs_x86.X86_OP_REG and (op.access & capstone.CS_AC_WRITE):
                name = CAPSTONE_REG_NAMES.get(op.reg)
                if name is not None:
                    writes.add(name)
        writes.update(_implicit_writes(base, prefixes, ops, insn))

    return Instruction(
        va=insn.address,
        size=insn.size,
        kind=kind,
        target=target,
        writes=canonical_writes(writes),
        call_reg=call_reg,
        iat_load=iat_load,
    )


def make_disassembler() -> capstone.Cs:
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    md.detail = True
    return md


class ByteWindowDecoder:
    """On-demand x86-32 single-instruction decoder bounded to [start_va, end_va)."""

    def __init__(self, start_va: int, code: bytes, md: capstone.Cs) -> None:
        self._start_va = start_va
        self._end_va = start_va + len(code)
        self._code = code
        self._md = md
        self._cache: dict[int, Optional[Instruction]] = {}

    def __call__(self, va: int) -> Optional[Instruction]:
        if va in self._cache:
            return self._cache[va]
        if not (self._start_va <= va < self._end_va):
            self._cache[va] = None
            return None
        offset = va - self._start_va
        chunk = self._code[offset : offset + MAX_X86_INSN_LEN]
        decoded = list(self._md.disasm(chunk, va, count=1))
        if not decoded:
            self._cache[va] = None
            return None
        raw = decoded[0]
        if raw.address != va or va + raw.size > self._end_va:
            self._cache[va] = None
            return None
        insn = decode_capstone_insn(raw)
        self._cache[va] = insn
        return insn


def analyze_window(
    load: LoadSite,
    window_end: int,
    candidates: Sequence[CandidateSite],
    decode: Callable[[int], Optional[Instruction]],
) -> list[SiteResult]:
    if load.register not in GPR32_NAMES:
        raise ValueError(f"unsupported register on load {load.site_va:08X}")
    if window_end <= load.site_va:
        raise ValueError(f"invalid window bounds for load {load.site_va:08X}")

    load_insn = decode(load.site_va)
    if (
        load_insn is None
        or load_insn.va != load.site_va
        or load_insn.size <= 0
        or load.site_va + load_insn.size > window_end
        or load_insn.iat_load != (load.register, load.iat_va)
    ):
        raise ValueError(f"invalid IAT load instruction at {load.site_va:08X}")

    tracked = load.register
    candidate_map: dict[int, CandidateSite] = {}
    for cand in candidates:
        if cand.site_va in candidate_map:
            raise ValueError(f"duplicate candidate VA {cand.site_va:08X}")
        if (
            cand.load_va != load.site_va
            or cand.source != load.source
            or cand.iat_va != load.iat_va
            or cand.register != load.register
        ):
            raise ValueError(f"candidate {cand.site_va:08X} metadata disagrees with load {load.site_va:08X}")
        candidate_map[cand.site_va] = cand

    observed_states: dict[int, set[bool]] = {va: set() for va in candidate_map}
    mismatched_sites: set[int] = set()
    instruction_ends = {load.site_va: load.site_va + load_insn.size}

    # Finite state space: (va, reg_intact) within [load.site_va, window_end).
    # Deduplicating visited states guarantees termination on all loops.
    visited: set[tuple[int, bool]] = set()
    queue: deque[tuple[int, bool]] = deque()
    first_va = load.site_va + load_insn.size
    if load.site_va <= first_va < window_end:
        queue.append((first_va, True))

    while queue:
        va, intact = queue.popleft()
        if (va, intact) in visited:
            continue
        visited.add((va, intact))

        if not (load.site_va <= va < window_end):
            continue

        insn = decode(va)
        if insn is None or insn.va != va or insn.size <= 0 or va + insn.size > window_end:
            continue

        instruction_ends[va] = va + insn.size

        cand = candidate_map.get(va)
        if cand is not None:
            if insn.kind == "call" and insn.call_reg == cand.register:
                observed_states[va].add(intact)
            else:
                mismatched_sites.add(va)

        if insn.iat_load == (tracked, load.iat_va):
            next_intact = True
        elif tracked in canonical_writes(insn.writes):
            next_intact = False
        elif insn.kind == "call" and tracked not in ABI_NONVOLATILE_REGS:
            next_intact = False
        else:
            next_intact = intact

        fallthrough = va + insn.size
        if insn.kind in ("seq", "call"):
            successors: tuple[int, ...] = (fallthrough,)
        elif insn.kind == "jmp":
            successors = (insn.target,) if insn.target is not None else ()
        elif insn.kind == "jcc":
            successors = (fallthrough, insn.target) if insn.target is not None else ()
        elif insn.kind in ("exit", "unresolved_branch"):
            successors = ()
        else:
            raise ValueError(f"unknown instruction kind: {insn.kind!r}")

        for nxt in successors:
            if load.site_va <= nxt < window_end and (nxt, next_intact) not in visited:
                queue.append((nxt, next_intact))

    results: list[SiteResult] = []
    for cand in sorted(candidates, key=lambda c: c.site_va):
        va = cand.site_va
        # Reject a hit embedded in another instruction, and a reachable
        # branch landing inside the candidate's own operand bytes.
        end = instruction_ends.get(va, va)
        overlapped = any(a < va < b or va < a < end for a, b in instruction_ends.items())
        states = observed_states[va]
        if overlapped or va in mismatched_sites or not states:
            category = CATEGORY_UNRESOLVED
        elif states == {True}:
            category = CATEGORY_INTACT
        elif states == {False}:
            category = CATEGORY_REDEFINED
        else:
            category = CATEGORY_AMBIGUOUS
        results.append(SiteResult(site_va=va, source=cand.source, category=category))
    return results


def analyze_window_bytes(
    load: LoadSite,
    code: bytes,
    candidates: Sequence[CandidateSite],
    md: Optional[capstone.Cs] = None,
) -> list[SiteResult]:
    decoder = ByteWindowDecoder(load.site_va, code, md or make_disassembler())
    return analyze_window(load, load.site_va + len(code), candidates, decoder)


def check_pe(
    pe,
    loads: Mapping[int, LoadSite],
    candidates: Sequence[CandidateSite],
    windows: Mapping[int, int] = WINDOWS,
    expected_iat: Mapping[str, int] = EXPECTED_IAT,
) -> list[SiteResult]:
    verify_pe_header(pe)
    verify_iat_slots(pe, expected_iat)

    by_load: dict[int, list[CandidateSite]] = {va: [] for va in loads}
    for cand in candidates:
        by_load[cand.load_va].append(cand)

    md = make_disassembler()
    results: list[SiteResult] = []
    for load_va in sorted(loads):
        load = loads[load_va]
        window_end = windows[load_va]
        code = read_window_code(pe, load_va, window_end)
        results.extend(analyze_window_bytes(load, code, by_load[load_va], md=md))
    return sorted(results, key=lambda r: r.site_va)


def check_image(
    image: Path,
    csv_path: Path = DEFAULT_CSV_PATH,
) -> tuple[list[SiteResult], dict[str, int]]:
    data = load_image(image)
    loads, candidates = load_clock_csv(csv_path)
    pe = pefile.PE(data=data, fast_load=True)
    try:
        verify_pe_header(pe)
        pe.parse_data_directories(
            directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]]
        )
        results = check_pe(pe, loads, candidates)
    finally:
        pe.close()

    loads_by_source: dict[str, int] = {name: 0 for name in sorted(EXPECTED_IAT)}
    for load in loads.values():
        loads_by_source[load.source] = loads_by_source.get(load.source, 0) + 1
    return results, loads_by_source


def format_report(results: Sequence[SiteResult], loads_by_source: Mapping[str, int]) -> str:
    lines = [f"{r.site_va:08X} {r.source} {r.category}" for r in sorted(results, key=lambda x: x.site_va)]

    sources = sorted(set(loads_by_source) | {r.source for r in results})
    total_counts = {cat: 0 for cat in CATEGORIES}
    total_loads = sum(loads_by_source.values())

    for source in sources:
        source_results = [r for r in results if r.source == source]
        counts = {cat: 0 for cat in CATEGORIES}
        for r in source_results:
            counts[r.category] += 1
            total_counts[r.category] += 1
        lines.append(
            f"{source} loads={loads_by_source.get(source, 0)} sites={len(source_results)} "
            + " ".join(f"{cat}={counts[cat]}" for cat in CATEGORIES)
        )

    lines.append(
        f"total loads={total_loads} sites={len(results)} "
        + " ".join(f"{cat}={total_counts[cat]}" for cat in CATEGORIES)
    )
    return "\n".join(lines)


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Static consistency check for register-based GetTickCount and rand candidates."
    )
    parser.add_argument("--image", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        results, loads_by_source = check_image(args.image, DEFAULT_CSV_PATH)
    except (OSError, ValueError, pefile.PEFormatError, capstone.CsError) as error:
        print(f"clock check failed: {error}", file=sys.stderr)
        return 1
    print(format_report(results, loads_by_source))
    return 0 if all(r.category == CATEGORY_INTACT for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
