"""Verify zero-flag world batch COM argument setup offline.

Accepts only the hash-pinned 1.0.0.1 scratch .bin via oracle.load_image.
Executes only the minimal fixed argument setup spans on synthetic registers,
stack and read-only memory, stopping before each external COM call.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct
import sys
from typing import Optional

import capstone
from capstone import x86 as cs_x86
import pefile
from unicorn import (
    UC_ARCH_X86,
    UC_HOOK_CODE,
    UC_MODE_32,
    UC_PROT_EXEC,
    UC_PROT_READ,
    UC_PROT_WRITE,
    Uc,
    UcError,
)
from unicorn import x86_const as uc_x86

import oracle

PAGE = 4096
PE_MACHINE_I386 = 0x14C
PE32_MAGIC = 0x10B
EXPECTED_BASE = 0x00400000
MAX_BATCH_VERTICES = 1450
ARG_COUNT = 8
ARG_BYTES = ARG_COUNT * 4
MAX_SPAN_STEPS = 20

# Direct3D 7 constants from Windows SDK headers.
D3DVOP_TRANSFORM_CLIP_LIGHT = 0x0405
D3DPT_TRIANGLELIST = 4
SLOT_VB_UNLOCK = 0x10
SLOT_VB_PROCESS_VERTICES = 0x14
SLOT_DEV_DRAW_INDEXED_VB = 0x80
D3D_OK = 0

# Parser, context and stack offsets observed in build 1.0.0.1.
OFF_PARSER_CTX = 0x4210
OFF_PARSER_ZERO_FLAG = 0x49A6
OFF_PARSER_UV_MODE = 0x49AA
OFF_PARSER_INDICES = 0x71DC
OFF_CTX_DEVICE = 0x38
OFF_STACK_INDEX_COUNT = 0x18

# Synthetic memory map above the x86 image.
STACK_BASE = 0x10000000
STACK_SIZE = PAGE
INITIAL_ESP = STACK_BASE + 0x800
PARSER_BASE = 0x11000000
PARSER_SIZE = 8 * PAGE
OBJECTS_BASE = 0x12000000
OBJECTS_SIZE = PAGE

# Intentionally unmapped pointer bases for vtables and index buffer identity.
UNMAPPED_DEVICE_VTABLE_BASE = 0x20001000
UNMAPPED_SRC_VB_VTABLE_BASE = 0x20002000
UNMAPPED_DST_VB_VTABLE_BASE = 0x20003000
UNMAPPED_INDEX_BUF_BASE = 0x30001000

POISON_EAX = 0x40000001
POISON_ECX = 0x40000002
POISON_EDX = 0x40000003
CODE_TRAP_BYTE = 0xCC
DATA_SENTINEL_BYTE = 0xA5
POPPED_STACK_SENTINEL_BYTE = 0x5A

CS_TO_UC_VOLATILE = {
    cs_x86.X86_REG_EAX: uc_x86.UC_X86_REG_EAX,
    cs_x86.X86_REG_ECX: uc_x86.UC_X86_REG_ECX,
    cs_x86.X86_REG_EDX: uc_x86.UC_X86_REG_EDX,
}
ALLOWED_MOV_DST = frozenset(CS_TO_UC_VOLATILE.keys())
ALLOWED_PUSH_REGS = frozenset({
    cs_x86.X86_REG_EAX,
    cs_x86.X86_REG_ECX,
    cs_x86.X86_REG_EDX,
    cs_x86.X86_REG_EBX,
    cs_x86.X86_REG_ESI,
    cs_x86.X86_REG_EDI,
})
ALLOWED_MOV_OFFSETS = {
    cs_x86.X86_REG_EBP: frozenset({OFF_PARSER_CTX, OFF_PARSER_INDICES}),
    cs_x86.X86_REG_ESP: frozenset({OFF_STACK_INDEX_COUNT, OFF_STACK_INDEX_COUNT + 4}),
    cs_x86.X86_REG_EAX: frozenset({0, OFF_CTX_DEVICE}),
    cs_x86.X86_REG_ECX: frozenset({0, OFF_CTX_DEVICE}),
    cs_x86.X86_REG_EDX: frozenset({0, OFF_CTX_DEVICE}),
    cs_x86.X86_REG_EDI: frozenset({0}),
}


@dataclass(frozen=True)
class SetupSpan:
    name: str
    method: str
    start: int
    call_va: int
    call_size: int
    vtable_slot: int
    allowed_imms: frozenset[int]


@dataclass(frozen=True)
class PathSpec:
    name: str
    guard_va: int
    nonzero_target: int
    unlock_va: Optional[int]
    process_span: SetupSpan
    draw_span: SetupSpan
    expected_draw_vb_role: str


@dataclass(frozen=True)
class ValidatedSpan:
    spec: SetupSpan
    code: bytes
    expected_trace: tuple[tuple[int, int], ...]
    vtable_uc_reg: int


@dataclass(frozen=True)
class SyntheticBatch:
    label: str
    vertex_count: int
    index_count: int
    parser_ptr: int
    ctx_ptr: int
    device_ptr: int
    device_vtable: int
    src_vb_ptr: int
    src_vb_vtable: int
    dst_vb_ptr: int
    dst_vb_vtable: int
    index_ptr: int


@dataclass(frozen=True)
class ProcessArgs:
    dest_vb: int
    vertex_op: int
    dest_index: int
    vertex_count: int
    src_vb: int
    src_index: int
    device: int
    flags: int


@dataclass(frozen=True)
class DrawArgs:
    device: int
    prim_type: int
    vertex_buffer: int
    start_vertex: int
    num_vertices: int
    indices: int
    index_count: int
    flags: int


PATHS = (
    PathSpec(
        name="intermediate",
        guard_va=0x004FEC52,
        nonzero_target=0x004FED8B,
        unlock_va=0x004FED31,
        process_span=SetupSpan(
            name="intermediate_process",
            method="ProcessVertices",
            start=0x004FED34,
            call_va=0x004FED4E,
            call_size=3,
            vtable_slot=SLOT_VB_PROCESS_VERTICES,
            allowed_imms=frozenset({0, D3DVOP_TRANSFORM_CLIP_LIGHT}),
        ),
        draw_span=SetupSpan(
            name="intermediate_draw",
            method="DrawIndexedPrimitiveVB",
            start=0x004FED51,
            call_va=0x004FED71,
            call_size=6,
            vtable_slot=SLOT_DEV_DRAW_INDEXED_VB,
            allowed_imms=frozenset({0, D3DPT_TRIANGLELIST}),
        ),
        expected_draw_vb_role="dst",
    ),
    PathSpec(
        name="final",
        guard_va=0x00500BEC,
        nonzero_target=0x00500D0B,
        unlock_va=None,
        process_span=SetupSpan(
            name="final_process",
            method="ProcessVertices",
            start=0x00500CC0,
            call_va=0x00500CDA,
            call_size=3,
            vtable_slot=SLOT_VB_PROCESS_VERTICES,
            allowed_imms=frozenset({0, D3DVOP_TRANSFORM_CLIP_LIGHT}),
        ),
        draw_span=SetupSpan(
            name="final_draw",
            method="DrawIndexedPrimitiveVB",
            start=0x00500CDD,
            call_va=0x00500CFD,
            call_size=6,
            vtable_slot=SLOT_DEV_DRAW_INDEXED_VB,
            allowed_imms=frozenset({0, D3DPT_TRIANGLELIST}),
        ),
        expected_draw_vb_role="src",
    ),
)

BATCH_SHAPES = (
    ("boundary_min_tri", 3, 3),
    ("boundary_unit_vb", 1, 3),
    ("mid_batch", 321, 966),
    ("boundary_near_cap", 1449, 4347),
    ("boundary_max_cap", 1450, 8700),
)


def make_batches() -> tuple[SyntheticBatch, ...]:
    batches: list[SyntheticBatch] = []
    for idx, (label, vcount, icount) in enumerate(BATCH_SHAPES):
        if vcount <= 0 or vcount > MAX_BATCH_VERTICES or icount <= 0 or icount > 0xFFFF:
            raise ValueError(f"bad synthetic batch counts for {label}")
        obj_delta = idx * 0x10
        vtable_delta = idx * 0x100
        batch = SyntheticBatch(
            label=label,
            vertex_count=vcount,
            index_count=icount,
            parser_ptr=PARSER_BASE + 0x40 * (idx + 1),
            ctx_ptr=OBJECTS_BASE + 0x100 + obj_delta,
            device_ptr=OBJECTS_BASE + 0x300 + obj_delta,
            device_vtable=UNMAPPED_DEVICE_VTABLE_BASE + vtable_delta,
            src_vb_ptr=OBJECTS_BASE + 0x500 + obj_delta,
            src_vb_vtable=UNMAPPED_SRC_VB_VTABLE_BASE + vtable_delta,
            dst_vb_ptr=OBJECTS_BASE + 0x700 + obj_delta,
            dst_vb_vtable=UNMAPPED_DST_VB_VTABLE_BASE + vtable_delta,
            index_ptr=UNMAPPED_INDEX_BUF_BASE + vtable_delta,
        )
        identities = {
            0,
            D3DPT_TRIANGLELIST,
            D3DVOP_TRANSFORM_CLIP_LIGHT,
            batch.vertex_count,
            batch.index_count,
            batch.parser_ptr,
            batch.ctx_ptr,
            batch.device_ptr,
            batch.device_vtable,
            batch.src_vb_ptr,
            batch.src_vb_vtable,
            batch.dst_vb_ptr,
            batch.dst_vb_vtable,
            batch.index_ptr,
        }
        expected_distinct = 13 if batch.vertex_count == batch.index_count else 14
        if len(identities) != expected_distinct:
            raise ValueError(f"non-distinct synthetic identities in {label}")
        batches.append(batch)
    if not any(b.vertex_count != b.index_count for b in batches):
        raise ValueError("need asymmetric vertex and index counts")
    return tuple(batches)


def read_exec_bytes(pe: pefile.PE, start_va: int, size: int) -> bytes:
    if size <= 0 or start_va < oracle.BASE:
        raise ValueError(f"invalid executable span {start_va:08X} size {size}")
    rva = start_va - oracle.BASE
    section = pe.get_section_by_rva(rva)
    end_section = pe.get_section_by_rva(rva + size - 1)
    if (section is None or end_section is None
            or section.VirtualAddress != end_section.VirtualAddress
            or not (section.Characteristics & 0x20000000)):
        raise ValueError(f"span {start_va:08X} outside single executable section")
    data = pe.get_data(rva, size)
    if len(data) != size:
        raise ValueError(f"truncated executable span at {start_va:08X}")
    return data


def make_decoder() -> capstone.Cs:
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    decoder.detail = True
    return decoder


def validate_indirect_call(
    pe: pefile.PE,
    decoder: capstone.Cs,
    call_va: int,
    expected_size: int,
    expected_slot: int,
    label: str,
) -> int:
    code = read_exec_bytes(pe, call_va, expected_size)
    insns = list(decoder.disasm(code, call_va))
    if len(insns) != 1:
        raise ValueError(f"{label} at {call_va:08X} did not decode as one instruction")
    insn = insns[0]
    if (insn.address != call_va or insn.size != expected_size
            or insn.mnemonic != "call" or len(insn.operands) != 1):
        raise ValueError(f"{label} at {call_va:08X} is not expected indirect call")
    op = insn.operands[0]
    if (op.type != cs_x86.X86_OP_MEM or op.size != 4
            or op.mem.segment != cs_x86.X86_REG_INVALID
            or op.mem.index != cs_x86.X86_REG_INVALID
            or op.mem.scale not in (0, 1)
            or op.mem.disp != expected_slot
            or op.mem.base not in CS_TO_UC_VOLATILE):
        raise ValueError(f"{label} at {call_va:08X} has unexpected call operand")
    return CS_TO_UC_VOLATILE[op.mem.base]


def validate_zero_flag_guard(
    pe: pefile.PE,
    decoder: capstone.Cs,
    guard_va: int,
    nonzero_target: int,
    label: str,
) -> None:
    code = read_exec_bytes(pe, guard_va, 14)
    insns = list(decoder.disasm(code, guard_va))
    if len(insns) != 2:
        raise ValueError(f"{label} guard at {guard_va:08X} decoded unexpectedly")
    cmp_insn, jcc_insn = insns
    if (cmp_insn.address != guard_va or cmp_insn.size != 8
            or cmp_insn.mnemonic != "cmp" or len(cmp_insn.operands) != 2):
        raise ValueError(f"{label} guard cmp mismatch at {guard_va:08X}")
    lhs, rhs = cmp_insn.operands
    if (lhs.type != cs_x86.X86_OP_MEM or lhs.size != 2
            or lhs.mem.segment != cs_x86.X86_REG_INVALID
            or lhs.mem.base != cs_x86.X86_REG_EBP
            or lhs.mem.index != cs_x86.X86_REG_INVALID
            or lhs.mem.scale not in (0, 1)
            or lhs.mem.disp != OFF_PARSER_ZERO_FLAG
            or rhs.type != cs_x86.X86_OP_IMM or rhs.imm != 0):
        raise ValueError(f"{label} guard cmp operand mismatch at {guard_va:08X}")
    if (jcc_insn.address != guard_va + 8 or jcc_insn.size != 6
            or jcc_insn.mnemonic != "jne" or len(jcc_insn.operands) != 1):
        raise ValueError(f"{label} guard branch mismatch at {guard_va + 8:08X}")
    target = jcc_insn.operands[0]
    if target.type != cs_x86.X86_OP_IMM or (target.imm & 0xFFFFFFFF) != nonzero_target:
        raise ValueError(f"{label} guard branch target mismatch at {guard_va + 8:08X}")


def validate_setup_span(
    pe: pefile.PE,
    decoder: capstone.Cs,
    spec: SetupSpan,
) -> ValidatedSpan:
    size = spec.call_va - spec.start
    if size <= 0:
        raise ValueError(f"{spec.name} has non-positive span length")
    if (spec.start & ~(PAGE - 1)) != ((spec.call_va - 1) & ~(PAGE - 1)):
        raise ValueError(f"{spec.name} crosses a page boundary")
    code = read_exec_bytes(pe, spec.start, size)
    insns = list(decoder.disasm(code, spec.start))
    if (not insns or insns[0].address != spec.start
            or sum(i.size for i in insns) != size
            or insns[-1].address + insns[-1].size != spec.call_va):
        raise ValueError(f"{spec.name} decode did not cover exact span")
    if len(insns) > MAX_SPAN_STEPS:
        raise ValueError(f"{spec.name} exceeds bounded instruction count")

    push_count = 0
    for insn in insns:
        if insn.mnemonic == "mov":
            if len(insn.operands) != 2:
                raise ValueError(f"{spec.name} unexpected mov operand count at {insn.address:08X}")
            dst, src = insn.operands
            if dst.type != cs_x86.X86_OP_REG or dst.size != 4 or dst.reg not in ALLOWED_MOV_DST:
                raise ValueError(f"{spec.name} disallowed mov destination at {insn.address:08X}")
            if (src.type != cs_x86.X86_OP_MEM or src.size != 4
                    or src.mem.segment != cs_x86.X86_REG_INVALID
                    or src.mem.index != cs_x86.X86_REG_INVALID
                    or src.mem.scale not in (0, 1)
                    or src.mem.base not in ALLOWED_MOV_OFFSETS
                    or src.mem.disp not in ALLOWED_MOV_OFFSETS[src.mem.base]):
                raise ValueError(f"{spec.name} disallowed mov source at {insn.address:08X}")
        elif insn.mnemonic == "push":
            if len(insn.operands) != 1:
                raise ValueError(f"{spec.name} unexpected push operand count at {insn.address:08X}")
            op = insn.operands[0]
            if op.type == cs_x86.X86_OP_REG:
                if op.size != 4 or op.reg not in ALLOWED_PUSH_REGS:
                    raise ValueError(f"{spec.name} disallowed push register at {insn.address:08X}")
            elif op.type == cs_x86.X86_OP_IMM:
                if op.imm not in spec.allowed_imms:
                    raise ValueError(f"{spec.name} disallowed push immediate at {insn.address:08X}")
            else:
                raise ValueError(f"{spec.name} disallowed push operand kind at {insn.address:08X}")
            push_count += 1
        else:
            raise ValueError(f"{spec.name} disallowed instruction at {insn.address:08X}")

    if push_count != ARG_COUNT:
        raise ValueError(f"{spec.name} pushed {push_count} arguments instead of {ARG_COUNT}")

    vtable_uc_reg = validate_indirect_call(
        pe,
        decoder,
        spec.call_va,
        spec.call_size,
        spec.vtable_slot,
        f"{spec.name} {spec.method}",
    )
    trace = tuple((i.address, i.size) for i in insns)
    return ValidatedSpan(spec=spec, code=code, expected_trace=trace, vtable_uc_reg=vtable_uc_reg)


def check_stack_sentinels(mu: Uc, expected_index_count: int, label: str) -> None:
    stack = bytes(mu.mem_read(STACK_BASE, STACK_SIZE))
    arg_start = (INITIAL_ESP - ARG_BYTES) - STACK_BASE
    arg_end = INITIAL_ESP - STACK_BASE
    icount_start = (INITIAL_ESP + OFF_STACK_INDEX_COUNT) - STACK_BASE
    icount_end = icount_start + 4
    if stack[:arg_start] != bytes([DATA_SENTINEL_BYTE]) * arg_start:
        raise ValueError(f"{label} corrupted stack below argument frame")
    if stack[arg_end:icount_start] != bytes([DATA_SENTINEL_BYTE]) * (icount_start - arg_end):
        raise ValueError(f"{label} corrupted stack above argument frame")
    if struct.unpack_from("<I", stack, icount_start)[0] != expected_index_count:
        raise ValueError(f"{label} modified index count stack slot")
    tail_len = STACK_SIZE - icount_end
    if stack[icount_end:] != bytes([DATA_SENTINEL_BYTE]) * tail_len:
        raise ValueError(f"{label} corrupted stack above index count slot")


def run_span(
    mu: Uc,
    span: ValidatedSpan,
    batch: SyntheticBatch,
    expected_vtable: int,
) -> tuple[int, ...]:
    allowed_addrs = {addr for addr, _ in span.expected_trace}
    executed: list[tuple[int, int]] = []
    violations: list[tuple[int, int]] = []

    def on_code(uc: Uc, address: int, size: int, _user_data: object) -> None:
        if address not in allowed_addrs or len(executed) >= MAX_SPAN_STEPS:
            violations.append((address, size))
            uc.emu_stop()
            return
        executed.append((address, size))

    handle = mu.hook_add(UC_HOOK_CODE, on_code)
    try:
        mu.emu_start(span.spec.start, span.spec.call_va, count=MAX_SPAN_STEPS)
    finally:
        mu.hook_del(handle)

    if violations:
        bad_va, _ = violations[0]
        raise ValueError(f"{span.spec.name} executed disallowed address {bad_va:08X}")
    if mu.reg_read(uc_x86.UC_X86_REG_EIP) != span.spec.call_va:
        raise ValueError(f"{span.spec.name} stopped at wrong EIP")
    if tuple(executed) != span.expected_trace:
        raise ValueError(f"{span.spec.name} executed trace mismatch")
    if mu.reg_read(uc_x86.UC_X86_REG_ESP) != INITIAL_ESP - ARG_BYTES:
        raise ValueError(f"{span.spec.name} wrong stack pointer at call site")
    if (mu.reg_read(uc_x86.UC_X86_REG_EBP) != batch.parser_ptr
            or mu.reg_read(uc_x86.UC_X86_REG_EBX) != batch.vertex_count
            or mu.reg_read(uc_x86.UC_X86_REG_ESI) != batch.src_vb_ptr
            or mu.reg_read(uc_x86.UC_X86_REG_EDI) != batch.dst_vb_ptr):
        raise ValueError(f"{span.spec.name} clobbered preserved register")
    if mu.reg_read(span.vtable_uc_reg) != expected_vtable:
        raise ValueError(f"{span.spec.name} wrong COM vtable register value")
    check_stack_sentinels(mu, batch.index_count, span.spec.name)
    raw_args = bytes(mu.mem_read(INITIAL_ESP - ARG_BYTES, ARG_BYTES))
    return struct.unpack("<8I", raw_args)


def execute_path(
    path_spec: PathSpec,
    proc_span: ValidatedSpan,
    draw_span: ValidatedSpan,
    batch: SyntheticBatch,
) -> tuple[ProcessArgs, DrawArgs]:
    code_page = proc_span.spec.start & ~(PAGE - 1)
    if (draw_span.spec.start & ~(PAGE - 1)) != code_page:
        raise ValueError(f"{path_spec.name} spans must share one code page")

    mu = Uc(UC_ARCH_X86, UC_MODE_32)
    mu.mem_map(code_page, PAGE, UC_PROT_READ | UC_PROT_WRITE)
    mu.mem_write(code_page, bytes([CODE_TRAP_BYTE]) * PAGE)
    mu.mem_write(proc_span.spec.start, proc_span.code)
    mu.mem_write(draw_span.spec.start, draw_span.code)
    mu.mem_protect(code_page, PAGE, UC_PROT_READ | UC_PROT_EXEC)

    mu.mem_map(PARSER_BASE, PARSER_SIZE, UC_PROT_READ | UC_PROT_WRITE)
    mu.mem_write(PARSER_BASE, bytes([DATA_SENTINEL_BYTE]) * PARSER_SIZE)
    mu.mem_write(batch.parser_ptr + OFF_PARSER_CTX, struct.pack("<I", batch.ctx_ptr))
    mu.mem_write(batch.parser_ptr + OFF_PARSER_ZERO_FLAG, struct.pack("<H", 0))
    mu.mem_write(batch.parser_ptr + OFF_PARSER_UV_MODE, struct.pack("<H", 0))
    mu.mem_write(batch.parser_ptr + OFF_PARSER_INDICES, struct.pack("<I", batch.index_ptr))
    mu.mem_protect(PARSER_BASE, PARSER_SIZE, UC_PROT_READ)

    mu.mem_map(OBJECTS_BASE, OBJECTS_SIZE, UC_PROT_READ | UC_PROT_WRITE)
    mu.mem_write(OBJECTS_BASE, bytes([DATA_SENTINEL_BYTE]) * OBJECTS_SIZE)
    mu.mem_write(batch.ctx_ptr + OFF_CTX_DEVICE, struct.pack("<I", batch.device_ptr))
    mu.mem_write(batch.device_ptr, struct.pack("<I", batch.device_vtable))
    mu.mem_write(batch.src_vb_ptr, struct.pack("<I", batch.src_vb_vtable))
    mu.mem_write(batch.dst_vb_ptr, struct.pack("<I", batch.dst_vb_vtable))
    mu.mem_protect(OBJECTS_BASE, OBJECTS_SIZE, UC_PROT_READ)

    mu.mem_map(STACK_BASE, STACK_SIZE, UC_PROT_READ | UC_PROT_WRITE)
    mu.mem_write(STACK_BASE, bytes([DATA_SENTINEL_BYTE]) * STACK_SIZE)
    mu.mem_write(INITIAL_ESP + OFF_STACK_INDEX_COUNT, struct.pack("<I", batch.index_count))

    mu.reg_write(uc_x86.UC_X86_REG_EBP, batch.parser_ptr)
    mu.reg_write(uc_x86.UC_X86_REG_EBX, batch.vertex_count)
    mu.reg_write(uc_x86.UC_X86_REG_ESI, batch.src_vb_ptr)
    mu.reg_write(uc_x86.UC_X86_REG_EDI, batch.dst_vb_ptr)
    mu.reg_write(uc_x86.UC_X86_REG_ESP, INITIAL_ESP)
    mu.reg_write(uc_x86.UC_X86_REG_EAX, POISON_EAX)
    mu.reg_write(uc_x86.UC_X86_REG_ECX, POISON_ECX)
    mu.reg_write(uc_x86.UC_X86_REG_EDX, POISON_EDX)

    proc_tuple = run_span(mu, proc_span, batch, batch.dst_vb_vtable)
    proc_args = ProcessArgs(*proc_tuple)

    # Model a successful stdcall return from ProcessVertices before draw setup.
    mu.mem_write(INITIAL_ESP - ARG_BYTES, bytes([POPPED_STACK_SENTINEL_BYTE]) * ARG_BYTES)
    mu.reg_write(uc_x86.UC_X86_REG_ESP, INITIAL_ESP)
    mu.reg_write(uc_x86.UC_X86_REG_EAX, D3D_OK)
    mu.reg_write(uc_x86.UC_X86_REG_ECX, POISON_ECX)
    mu.reg_write(uc_x86.UC_X86_REG_EDX, POISON_EDX)

    draw_tuple = run_span(mu, draw_span, batch, batch.device_vtable)
    draw_args = DrawArgs(*draw_tuple)
    return proc_args, draw_args


def assert_path_result(
    path_spec: PathSpec,
    batch: SyntheticBatch,
    proc: ProcessArgs,
    draw: DrawArgs,
) -> None:
    expected_proc = ProcessArgs(
        dest_vb=batch.dst_vb_ptr,
        vertex_op=D3DVOP_TRANSFORM_CLIP_LIGHT,
        dest_index=0,
        vertex_count=batch.vertex_count,
        src_vb=batch.src_vb_ptr,
        src_index=0,
        device=batch.device_ptr,
        flags=0,
    )
    if proc != expected_proc:
        raise ValueError(f"{path_spec.name} {batch.label} ProcessVertices args mismatch")
    if proc.dest_vb == proc.src_vb:
        raise ValueError(f"{path_spec.name} {batch.label} ProcessVertices source equals dest")

    expected_vb = batch.dst_vb_ptr if path_spec.expected_draw_vb_role == "dst" else batch.src_vb_ptr
    forbidden_vb = batch.src_vb_ptr if path_spec.expected_draw_vb_role == "dst" else batch.dst_vb_ptr
    expected_draw = DrawArgs(
        device=batch.device_ptr,
        prim_type=D3DPT_TRIANGLELIST,
        vertex_buffer=expected_vb,
        start_vertex=0,
        num_vertices=batch.vertex_count,
        indices=batch.index_ptr,
        index_count=batch.index_count,
        flags=0,
    )
    if draw != expected_draw or draw.vertex_buffer == forbidden_vb:
        raise ValueError(f"{path_spec.name} {batch.label} DrawIndexedPrimitiveVB args mismatch")


def verify_image(image_path: Path) -> None:
    if oracle.BASE != EXPECTED_BASE:
        raise ValueError("oracle base mismatch")
    raw = oracle.load_image(image_path)
    pe = pefile.PE(data=raw, fast_load=True)
    try:
        if (pe.FILE_HEADER.Machine != PE_MACHINE_I386
                or pe.OPTIONAL_HEADER.Magic != PE32_MAGIC
                or pe.OPTIONAL_HEADER.ImageBase != EXPECTED_BASE):
            raise ValueError("expected build 1.0.0.1 x86 PE32 at 00400000")

        decoder = make_decoder()
        validated: dict[str, tuple[PathSpec, ValidatedSpan, ValidatedSpan]] = {}
        for path_spec in PATHS:
            validate_zero_flag_guard(
                pe, decoder, path_spec.guard_va, path_spec.nonzero_target, path_spec.name
            )
            if path_spec.unlock_va is not None:
                unlock_size = path_spec.process_span.start - path_spec.unlock_va
                validate_indirect_call(
                    pe,
                    decoder,
                    path_spec.unlock_va,
                    unlock_size,
                    SLOT_VB_UNLOCK,
                    f"{path_spec.name} Unlock",
                )
            if path_spec.process_span.call_va + path_spec.process_span.call_size != path_spec.draw_span.start:
                raise ValueError(f"{path_spec.name} process call does not abut draw setup")
            proc_span = validate_setup_span(pe, decoder, path_spec.process_span)
            draw_span = validate_setup_span(pe, decoder, path_spec.draw_span)
            validated[path_spec.name] = (path_spec, proc_span, draw_span)
    finally:
        pe.close()

    batches = make_batches()
    for batch in batches:
        results: dict[str, tuple[ProcessArgs, DrawArgs]] = {}
        for name, (path_spec, proc_span, draw_span) in validated.items():
            proc_args, draw_args = execute_path(path_spec, proc_span, draw_span, batch)
            assert_path_result(path_spec, batch, proc_args, draw_args)
            results[name] = (proc_args, draw_args)

        inter_proc, inter_draw = results["intermediate"]
        final_proc, final_draw = results["final"]
        if inter_proc != final_proc:
            raise ValueError(f"{batch.label} ProcessVertices diverged between paths")
        if (inter_draw.device != final_draw.device
                or inter_draw.prim_type != final_draw.prim_type
                or inter_draw.start_vertex != final_draw.start_vertex
                or inter_draw.num_vertices != final_draw.num_vertices
                or inter_draw.indices != final_draw.indices
                or inter_draw.index_count != final_draw.index_count
                or inter_draw.flags != final_draw.flags
                or inter_draw.vertex_buffer != batch.dst_vb_ptr
                or final_draw.vertex_buffer != batch.src_vb_ptr):
            raise ValueError(f"{batch.label} unexpected cross-path draw difference")

    total = len(batches)
    print(f"world_batch build=1.0.0.1 base={EXPECTED_BASE:08X} cases={total}/{total}")
    for path_spec in PATHS:
        _, proc_span, draw_span = validated[path_spec.name]
        draw_reg = "EDI" if path_spec.expected_draw_vb_role == "dst" else "ESI"
        print(
            f"{path_spec.name} {proc_span.spec.start:08X}->{proc_span.spec.call_va:08X} "
            f"{proc_span.spec.method} slot=+{proc_span.spec.vtable_slot:02X} "
            f"op={D3DVOP_TRANSFORM_CLIP_LIGHT:04X} flags=0 src=ESI dst=EDI "
            f"steps={len(proc_span.expected_trace)} cases={total}/{total}"
        )
        print(
            f"{path_spec.name} {draw_span.spec.start:08X}->{draw_span.spec.call_va:08X} "
            f"{draw_span.spec.method} slot=+{draw_span.spec.vtable_slot:02X} "
            f"prim={D3DPT_TRIANGLELIST} vb={draw_reg} start=0 flags=0 "
            f"steps={len(draw_span.expected_trace)} cases={total}/{total}"
        )
    print("sentinels unlock=004FED31 guards=004FEC52,00500BEC cross_path_diff=vb_only(EDI_vs_ESI)")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    args = parser.parse_args()
    try:
        verify_image(args.image)
    except (OSError, ValueError, UcError, pefile.PEFormatError, struct.error) as error:
        print(f"world batch check failed ({error})", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
