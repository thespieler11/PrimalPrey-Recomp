"""Bound the last ZF writer between the published slot store and fault."""
from collections import deque

from capstone.x86_const import X86_OP_IMM, X86_OP_REG


# In this small integer window, accept only operations with known ZF effects.
# A variable shift, call, indirect jump, or unfamiliar instruction ends a path
# with a review notice. Never guess its effect from a linear listing.
KEEP = frozenset('mov movsx movzx lea push pop xchg nop cdq cwde'.split())
WRITE = frozenset('cmp test add sub adc sbb inc dec neg and or xor'.split())
OTHER_JCC = frozenset('jb jae jge jl js jns jo jno jp jnp jecxz jcxz'.split())


def successors(insn, zf):
    """Return possible (next PC, ZF) pairs. Unknown operands allow both bits."""
    op = insn.mnemonic
    after = insn.address + insn.size
    if op == 'ret':
        return []  # This invocation ended without reaching the observed fault.
    if op in KEEP:
        return [(after, zf)]
    if op == 'xor':
        a, b = insn.operands
        if a.type == b.type == X86_OP_REG and a.reg == b.reg:
            return [(after, True)]
    if op in WRITE:
        return [(after, False), (after, True)]
    if op not in OTHER_JCC | {'jmp', 'je', 'jne', 'jg', 'jle', 'ja', 'jbe'}:
        raise ValueError('unmodelled instruction')
    if len(insn.operands) != 1 or insn.operands[0].type != X86_OP_IMM:
        raise ValueError('indirect branch')
    target = insn.operands[0].imm
    if op == 'jmp':
        return [(target, zf)]
    # ZF alone can decide equality and can rule out strict greater/above.
    if op in ('je', 'jne'):
        return [(target if (op == 'je') == zf else after, zf)]
    if zf and op in ('jg', 'ja', 'jle', 'jbe'):
        return [(target if op in ('jle', 'jbe') else after, zf)]
    return [(target, zf), (after, zf)]


def trace_flags(instructions, start, stop):
    """Collect candidate writers at entry to stop. None denotes incoming ZF.

    The finite state is (PC, most recent writer, possible ZF). Merging equal
    states bounds loops. Other flags and data dependencies remain unconstrained.
    """
    code = {i.address: i for i in instructions}
    if start not in code or stop not in code:
        raise ValueError('Missing flag trace boundary')
    pending = deque([(start, None, False), (start, None, True)])
    seen = set()
    writers = {False: set(), True: set()}
    gaps = set()
    while pending:
        state = pending.popleft()
        if state in seen:
            continue
        seen.add(state)
        pc, source, zf = state
        if pc == stop:
            writers[zf].add(source)
            continue
        insn = code[pc]
        try:
            edges = successors(insn, zf)
        except ValueError as exc:
            gaps.add(f'{pc:08X} {insn.mnemonic}: {exc}')
            continue
        if insn.mnemonic in WRITE:
            source = pc
        for target, bit in edges:
            if target in code:
                pending.append((target, source, bit))
            else:
                gaps.add(f'{pc:08X} to {target:08X} leaves decoded boundaries')
    return writers, gaps
