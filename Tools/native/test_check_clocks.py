"""Synthetic unit tests for Tools/native/check_clocks.py (no game inputs)."""
from __future__ import annotations

from contextlib import redirect_stderr
import io
from pathlib import Path
import re
import sys
import types
import unittest

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import check_clocks
from check_clocks import (
    CATEGORY_AMBIGUOUS,
    CATEGORY_INTACT,
    CATEGORY_REDEFINED,
    CATEGORY_UNRESOLVED,
    CandidateSite,
    Instruction,
    LoadSite,
    SiteResult,
)

BASE_VA = 0x401000
TICK_IAT = 0x005C0084
RAND_IAT = 0x005C07B0

# Assemble the synthetic operand from the address used by the mock import table.
LOAD_ESI = b"\x8b\x35" + TICK_IAT.to_bytes(4, "little")
LOAD_EBX = b"\x8b\x1d" + TICK_IAT.to_bytes(4, "little")
LOAD_EBP = b"\x8b\x2d" + TICK_IAT.to_bytes(4, "little")
LOAD_EAX = b"\x8b\x05" + TICK_IAT.to_bytes(4, "little")


def _load(va: int = BASE_VA, reg: str = "esi", iat: int = TICK_IAT, source: str = "GetTickCount") -> LoadSite:
    return LoadSite(source=source, site_va=va, iat_va=iat, register=reg)


def _cand(
    va: int,
    load_va: int = BASE_VA,
    reg: str = "esi",
    iat: int = TICK_IAT,
    source: str = "GetTickCount",
) -> CandidateSite:
    return CandidateSite(source=source, site_va=va, iat_va=iat, load_va=load_va, register=reg)


def _run_mocks(
    load: LoadSite,
    end_va: int,
    candidates: list[CandidateSite],
    insns: list[Instruction],
) -> dict[int, str]:
    table = {insn.va: insn for insn in insns}
    results = check_clocks.analyze_window(load, end_va, candidates, table.get)
    return {r.site_va: r.category for r in results}


def _run_bytes(
    load: LoadSite,
    code: bytes,
    offsets: list[int],
) -> dict[int, str]:
    cands = [_cand(load.site_va + off, load.site_va, load.register, load.iat_va, load.source) for off in offsets]
    results = check_clocks.analyze_window_bytes(load, code, cands)
    return {r.site_va - load.site_va: r.category for r in results}


class TestPathTracingMocks(unittest.TestCase):
    def test_straight_line_intact_and_nonvolatile_call_preserved(self) -> None:
        load = _load(reg="esi")
        insns = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "call", writes=frozenset({"esp"}), call_reg="esi"),
            Instruction(BASE_VA + 8, 5, "call", writes=frozenset({"esp"})),
            Instruction(BASE_VA + 13, 2, "call", writes=frozenset({"esp"}), call_reg="esi"),
            Instruction(BASE_VA + 15, 1, "exit"),
        ]
        got = _run_mocks(load, BASE_VA + 16, [_cand(BASE_VA + 6), _cand(BASE_VA + 13)], insns)
        self.assertEqual(got, {BASE_VA + 6: CATEGORY_INTACT, BASE_VA + 13: CATEGORY_INTACT})

    def test_volatile_register_clobbered_by_call(self) -> None:
        load = _load(reg="eax")
        insns = [
            Instruction(BASE_VA, 5, "seq", writes=frozenset({"eax"}), iat_load=("eax", TICK_IAT)),
            Instruction(BASE_VA + 5, 2, "call", writes=frozenset({"esp"}), call_reg="eax"),
            Instruction(BASE_VA + 7, 2, "call", writes=frozenset({"esp"}), call_reg="eax"),
            Instruction(BASE_VA + 9, 1, "exit"),
        ]
        got = _run_mocks(
            load,
            BASE_VA + 10,
            [_cand(BASE_VA + 5, reg="eax"), _cand(BASE_VA + 7, reg="eax")],
            insns,
        )
        self.assertEqual(got, {BASE_VA + 5: CATEGORY_INTACT, BASE_VA + 7: CATEGORY_REDEFINED})

    def test_diamond_branch_both_paths_intact(self) -> None:
        load = _load(reg="esi")
        insns = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "jcc", target=BASE_VA + 12),
            Instruction(BASE_VA + 8, 2, "seq", writes=frozenset({"eax"})),
            Instruction(BASE_VA + 10, 2, "jmp", target=BASE_VA + 14),
            Instruction(BASE_VA + 12, 2, "seq", writes=frozenset({"ecx"})),
            Instruction(BASE_VA + 14, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 16, 1, "exit"),
        ]
        got = _run_mocks(load, BASE_VA + 17, [_cand(BASE_VA + 14)], insns)
        self.assertEqual(got, {BASE_VA + 14: CATEGORY_INTACT})

    def test_diamond_branch_one_path_redefines_is_ambiguous(self) -> None:
        load = _load(reg="esi")
        insns = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "jcc", target=BASE_VA + 10),
            Instruction(BASE_VA + 8, 2, "seq", writes=frozenset({"esi"})),
            Instruction(BASE_VA + 10, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 12, 1, "exit"),
        ]
        got = _run_mocks(load, BASE_VA + 13, [_cand(BASE_VA + 10)], insns)
        self.assertEqual(got, {BASE_VA + 10: CATEGORY_AMBIGUOUS})

    def test_all_paths_redefine_via_subregisters(self) -> None:
        load = _load(reg="ebx")
        insns = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"ebx"}), iat_load=("ebx", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "jcc", target=BASE_VA + 12),
            Instruction(BASE_VA + 8, 2, "seq", writes=frozenset({"bh"})),
            Instruction(BASE_VA + 10, 2, "jmp", target=BASE_VA + 14),
            Instruction(BASE_VA + 12, 2, "seq", writes=frozenset({"bx"})),
            Instruction(BASE_VA + 14, 2, "call", call_reg="ebx"),
            Instruction(BASE_VA + 16, 1, "exit"),
        ]
        got = _run_mocks(load, BASE_VA + 17, [_cand(BASE_VA + 14, reg="ebx")], insns)
        self.assertEqual(got, {BASE_VA + 14: CATEGORY_REDEFINED})

    def test_reload_same_iat_restores_intact_but_other_iat_redefines(self) -> None:
        load = _load(reg="esi")
        insns = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "seq", writes=frozenset({"si"})),
            Instruction(BASE_VA + 8, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 14, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 16, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", RAND_IAT)),
            Instruction(BASE_VA + 22, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 24, 1, "exit"),
        ]
        got = _run_mocks(load, BASE_VA + 25, [_cand(BASE_VA + 14), _cand(BASE_VA + 22)], insns)
        self.assertEqual(got, {BASE_VA + 14: CATEGORY_INTACT, BASE_VA + 22: CATEGORY_REDEFINED})

    def test_exit_and_indirect_branch_block_subsequent_candidate(self) -> None:
        load = _load(reg="esi")
        after_exit = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 1, "exit"),
            Instruction(BASE_VA + 7, 2, "call", call_reg="esi"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 9, [_cand(BASE_VA + 7)], after_exit),
            {BASE_VA + 7: CATEGORY_UNRESOLVED},
        )

        after_indirect = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "unresolved_branch"),
            Instruction(BASE_VA + 8, 2, "call", call_reg="esi"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 10, [_cand(BASE_VA + 8)], after_indirect),
            {BASE_VA + 8: CATEGORY_UNRESOLVED},
        )

    def test_out_of_window_branches_stay_bounded(self) -> None:
        load = _load(reg="esi")
        cond_exit = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "jcc", target=BASE_VA + 0x200),
            Instruction(BASE_VA + 8, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 10, 1, "exit"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 11, [_cand(BASE_VA + 8)], cond_exit),
            {BASE_VA + 8: CATEGORY_INTACT},
        )

        uncond_exit = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "jmp", target=BASE_VA + 0x200),
            Instruction(BASE_VA + 8, 2, "call", call_reg="esi"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 10, [_cand(BASE_VA + 8)], uncond_exit),
            {BASE_VA + 8: CATEGORY_UNRESOLVED},
        )

    def test_loop_termination_intact_ambiguous_and_reload(self) -> None:
        load = _load(reg="esi")
        intact_loop = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 8, 2, "jcc", target=BASE_VA + 6),
            Instruction(BASE_VA + 10, 1, "exit"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 11, [_cand(BASE_VA + 6)], intact_loop),
            {BASE_VA + 6: CATEGORY_INTACT},
        )

        redefining_loop = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 8, 2, "seq", writes=frozenset({"esi"})),
            Instruction(BASE_VA + 10, 2, "jcc", target=BASE_VA + 6),
            Instruction(BASE_VA + 12, 1, "exit"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 13, [_cand(BASE_VA + 6)], redefining_loop),
            {BASE_VA + 6: CATEGORY_AMBIGUOUS},
        )

        reload_loop = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 8, 2, "seq", writes=frozenset({"esi"})),
            Instruction(BASE_VA + 10, 2, "jcc", target=BASE_VA),
            Instruction(BASE_VA + 12, 1, "exit"),
        ]
        self.assertEqual(
            _run_mocks(load, BASE_VA + 13, [_cand(BASE_VA + 6)], reload_loop),
            {BASE_VA + 6: CATEGORY_INTACT},
        )

    def test_false_positives_wrong_register_non_call_and_misaligned(self) -> None:
        load = _load(reg="esi")
        insns = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "call", call_reg="edi"),
            Instruction(BASE_VA + 8, 2, "call", call_reg=None),
            Instruction(BASE_VA + 10, 5, "seq"),
            Instruction(BASE_VA + 15, 1, "exit"),
        ]
        cands = [
            _cand(BASE_VA + 6),   # wrong register
            _cand(BASE_VA + 8),   # non-register call operand
            _cand(BASE_VA + 10),  # non-call instruction
            _cand(BASE_VA + 12),  # misaligned inside 5-byte instruction at +10
        ]
        got = _run_mocks(load, BASE_VA + 16, cands, insns)
        self.assertEqual(
            got,
            {
                BASE_VA + 6: CATEGORY_UNRESOLVED,
                BASE_VA + 8: CATEGORY_UNRESOLVED,
                BASE_VA + 10: CATEGORY_UNRESOLVED,
                BASE_VA + 12: CATEGORY_UNRESOLVED,
            },
        )

    def test_branch_into_call_operand(self) -> None:
        insns = [
            Instruction(BASE_VA, 6, "seq", iat_load=("esi", TICK_IAT)),
            Instruction(BASE_VA + 6, 2, "jcc", target=BASE_VA + 9),
            Instruction(BASE_VA + 8, 2, "call", call_reg="esi"),
            Instruction(BASE_VA + 9, 1, "exit"),
        ]
        got = _run_mocks(_load(), BASE_VA + 10, [_cand(BASE_VA + 8)], insns)
        self.assertEqual(got, {BASE_VA + 8: CATEGORY_UNRESOLVED})

    def test_invalid_load_instruction_raises(self) -> None:
        load = _load(reg="esi", iat=TICK_IAT)
        wrong_iat = [
            Instruction(BASE_VA, 6, "seq", writes=frozenset({"esi"}), iat_load=("esi", RAND_IAT)),
        ]
        with self.assertRaises(ValueError):
            _run_mocks(load, BASE_VA + 6, [], wrong_iat)


class TestCapstoneSyntheticBytes(unittest.TestCase):
    def test_branch_and_intervening_call_intact(self) -> None:
        # mov esi, [iat]; call esi; call +0x100; je +2; nop; nop; call esi; ret
        code = LOAD_ESI + b"\xff\xd6\xe8\x00\x01\x00\x00\x74\x02\x90\x90\xff\xd6\xc3"
        got = _run_bytes(_load(reg="esi"), code, [6, 17])
        self.assertEqual(got, {6: CATEGORY_INTACT, 17: CATEGORY_INTACT})

    def test_ambiguous_branch_and_subregister_redefinitions(self) -> None:
        # je +2; xor esi, esi; call esi; ret
        ambiguous = LOAD_ESI + b"\x74\x02\x31\xf6\xff\xd6\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), ambiguous, [10]), {10: CATEGORY_AMBIGUOUS})

        # xor si, si; call esi; ret
        sub_si = LOAD_ESI + b"\x66\x31\xf6\xff\xd6\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), sub_si, [9]), {9: CATEGORY_REDEFINED})

        # mov bh, 1; call ebx; ret
        sub_bh = LOAD_EBX + b"\xb7\x01\xff\xd3\xc3"
        self.assertEqual(_run_bytes(_load(reg="ebx"), sub_bh, [8]), {8: CATEGORY_REDEFINED})

        # mov bl, 0; call ebx; ret
        sub_bl = LOAD_EBX + b"\xb3\x00\xff\xd3\xc3"
        self.assertEqual(_run_bytes(_load(reg="ebx"), sub_bl, [8]), {8: CATEGORY_REDEFINED})

    def test_loop_termination_and_backedge_redefinition(self) -> None:
        # call esi; jne -4 (back to +6); ret
        intact_loop = LOAD_ESI + b"\xff\xd6\x75\xfc\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), intact_loop, [6]), {6: CATEGORY_INTACT})

        # call esi; xor esi, esi; jne -6 (back to +6); ret
        redef_loop = LOAD_ESI + b"\xff\xd6\x31\xf6\x75\xfa\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), redef_loop, [6]), {6: CATEGORY_AMBIGUOUS})

    def test_false_positives_embedded_prefixed_operand_and_exit(self) -> None:
        # mov eax, 0x00D6FF00 embeds FF D6 at +8 inside a 5-byte instruction at +6.
        embedded = LOAD_ESI + b"\xb8\x00\xff\xd6\x00\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), embedded, [8]), {8: CATEGORY_UNRESOLVED})

        # 66 FF D6 is 16-bit `call si` at +6, with raw FF D6 at +7.
        prefixed = LOAD_ESI + b"\x66\xff\xd6\xc3"
        self.assertEqual(
            _run_bytes(_load(reg="esi"), prefixed, [6, 7]),
            {6: CATEGORY_UNRESOLVED, 7: CATEGORY_UNRESOLVED},
        )

        # call dword ptr [esi] (FF 16), call edi (FF D7), jmp esi (FF E6).
        for insn_bytes in (b"\xff\x16", b"\xff\xd7", b"\xff\xe6"):
            code = LOAD_ESI + insn_bytes + b"\xc3"
            self.assertEqual(_run_bytes(_load(reg="esi"), code, [6]), {6: CATEGORY_UNRESOLVED})

        # Unreachable after ret (C3) and after indirect jmp eax (FF E0).
        after_ret = LOAD_ESI + b"\xc3\xff\xd6"
        self.assertEqual(_run_bytes(_load(reg="esi"), after_ret, [7]), {7: CATEGORY_UNRESOLVED})

        after_indirect = LOAD_ESI + b"\xff\xe0\xff\xd6\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), after_indirect, [8]), {8: CATEGORY_UNRESOLVED})

    def test_implicit_writes_and_register_preserving_ops(self) -> None:
        # mov [esi], eax; lea esi, [esi+0]; mov esi, esi; movsd xmm0, [esi]; call esi; ret
        preserving = LOAD_ESI + b"\x89\x06\x8d\x76\x00\x8b\xf6\xf2\x0f\x10\x06\xff\xd6\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), preserving, [17]), {17: CATEGORY_INTACT})

        # String movsd (A5) writes esi and edi.
        string_movsd = LOAD_ESI + b"\xa5\xff\xd6\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), string_movsd, [7]), {7: CATEGORY_REDEFINED})

        # cpuid (0F A2) writes ebx.
        cpuid = LOAD_EBX + b"\x0f\xa2\xff\xd3\xc3"
        self.assertEqual(_run_bytes(_load(reg="ebx"), cpuid, [8]), {8: CATEGORY_REDEFINED})

        # popad (61) writes all GPRs.
        popad = LOAD_ESI + b"\x61\xff\xd6\xc3"
        self.assertEqual(_run_bytes(_load(reg="esi"), popad, [7]), {7: CATEGORY_REDEFINED})

        # leave (C9) writes ebp and esp.
        leave = LOAD_EBP + b"\xc9\xff\xd5\xc3"
        self.assertEqual(_run_bytes(_load(reg="ebp"), leave, [7]), {7: CATEGORY_REDEFINED})

        # Volatile eax clobbered by direct call rel32.
        volatile_call = LOAD_EAX + b"\xe8\x00\x01\x00\x00\xff\xd0\xc3"
        self.assertEqual(_run_bytes(_load(reg="eax"), volatile_call, [11]), {11: CATEGORY_REDEFINED})


class TestValidationAndFormatting(unittest.TestCase):
    def test_image_validation_checks_suffix_size_and_hash(self) -> None:
        # Reject before reading any file. The fake paths have no read_bytes.
        bad_ext = types.SimpleNamespace(suffix=".txt")
        bad_size = types.SimpleNamespace(
            suffix=".bin", is_file=lambda: True, stat=lambda: types.SimpleNamespace(st_size=4)
        )
        for path in (bad_ext, bad_size):
            with self.assertRaises(ValueError):
                check_clocks.load_image(path)

        with self.assertRaises(ValueError):
            check_clocks.verify_image_bytes(b"\x00" * check_clocks.IMAGE_SIZE)

    def test_pe_header_and_iat_validation(self) -> None:
        def make_pe(machine=0x14C, magic=0x10B, base=0x400000, imports=None):
            pe = types.SimpleNamespace(
                FILE_HEADER=types.SimpleNamespace(Machine=machine),
                OPTIONAL_HEADER=types.SimpleNamespace(Magic=magic, ImageBase=base),
            )
            if imports is not None:
                pe.DIRECTORY_ENTRY_IMPORT = [types.SimpleNamespace(imports=imports)]
            return pe

        valid_imports = [
            types.SimpleNamespace(address=TICK_IAT, name=b"GetTickCount", import_by_ordinal=False),
            types.SimpleNamespace(address=RAND_IAT, name=b"rand", import_by_ordinal=False),
            types.SimpleNamespace(address=0x005C0100, name=None, import_by_ordinal=True),
        ]
        pe = make_pe(imports=valid_imports)
        check_clocks.verify_pe_header(pe)
        check_clocks.verify_iat_slots(pe)

        for bad in (make_pe(machine=0x8664), make_pe(magic=0x20B), make_pe(base=0x10000000)):
            with self.assertRaises(ValueError):
                check_clocks.verify_pe_header(bad)

        with self.assertRaises(ValueError):
            check_clocks.verify_iat_slots(make_pe(imports=None))

        swapped = [
            types.SimpleNamespace(address=TICK_IAT, name=b"rand", import_by_ordinal=False),
            types.SimpleNamespace(address=RAND_IAT, name=b"GetTickCount", import_by_ordinal=False),
        ]
        with self.assertRaises(ValueError):
            check_clocks.verify_iat_slots(make_pe(imports=swapped))

        ordinal = [
            types.SimpleNamespace(address=TICK_IAT, name=None, import_by_ordinal=True),
            types.SimpleNamespace(address=RAND_IAT, name=b"rand", import_by_ordinal=False),
        ]
        with self.assertRaises(ValueError):
            check_clocks.verify_iat_slots(make_pe(imports=ordinal))

    def test_csv_validation_accepts_valid_and_rejects_malformed(self) -> None:
        header = '"source","site_va","kind","iat_va","load_va","register","confidence"\n'
        valid_csv = (
            header
            + '"GetTickCount","00401000","IAT load","005C0084","","esi","high"\n'
            + '"GetTickCount","00401006","register candidate","005C0084","00401000","esi","medium"\n'
            + '"rand","00402000","IAT load","005C07B0","","ebx","high"\n'
            + '"rand","00402006","register candidate","005C07B0","00402000","ebx","medium"\n'
        )
        windows = {0x401000: 0x401020, 0x402000: 0x402020}
        loads, cands = check_clocks.parse_clock_csv(
            io.StringIO(valid_csv),
            windows=windows,
            expected_loads=2,
            expected_candidates=2,
        )
        self.assertEqual(len(loads), 2)
        self.assertEqual(len(cands), 2)

        bad_cases = [
            '"wrong","header"\n',
            valid_csv + '"GetTickCount","00401006","IAT call","005C0084","","","high"\n',  # duplicate VA
            header
            + '"GetTickCount","00401000","IAT load","005C0084","","esi","high"\n'
            + '"GetTickCount","00401006","register candidate","005C0084","00401000","edi","medium"\n'
            + '"rand","00402000","IAT load","005C07B0","","ebx","high"\n'
            + '"rand","00402006","register candidate","005C07B0","00402000","ebx","medium"\n',  # reg mismatch
            header
            + '"GetTickCount","00401000","IAT load","005C0084","","esi","high"\n'
            + '"GetTickCount","00401020","register candidate","005C0084","00401000","esi","medium"\n'
            + '"rand","00402000","IAT load","005C07B0","","ebx","high"\n'
            + '"rand","00402006","register candidate","005C07B0","00402000","ebx","medium"\n',  # outside window
        ]
        for text in bad_cases:
            with self.assertRaises(ValueError):
                check_clocks.parse_clock_csv(
                    io.StringIO(text),
                    windows=windows,
                    expected_loads=2,
                    expected_candidates=2,
                )

    def test_report_format_emits_only_va_source_category_and_totals(self) -> None:
        results = [
            SiteResult(0x402006, "rand", CATEGORY_INTACT),
            SiteResult(0x401006, "GetTickCount", CATEGORY_AMBIGUOUS),
            SiteResult(0x40100A, "GetTickCount", CATEGORY_UNRESOLVED),
        ]
        report = check_clocks.format_report(results, {"GetTickCount": 1, "rand": 1})
        lines = report.splitlines()
        self.assertEqual(len(lines), 6)
        site_re = re.compile(r"^[0-9A-F]{8} (GetTickCount|rand) (intact|ambiguous|redefined|unresolved)$")
        total_re = re.compile(
            r"^(GetTickCount|rand|total) loads=\d+ sites=\d+ intact=\d+ ambiguous=\d+ redefined=\d+ unresolved=\d+$"
        )
        for line in lines[:3]:
            self.assertRegex(line, site_re)
        for line in lines[3:]:
            self.assertRegex(line, total_re)
        self.assertEqual(
            lines[-1],
            "total loads=2 sites=3 intact=1 ambiguous=1 redefined=0 unresolved=1",
        )

    def test_cli_rejects_missing_image_and_unknown_args(self) -> None:
        err = io.StringIO()
        with redirect_stderr(err):
            rc = check_clocks.main(["--image", "nonexistent_scratch_image.bin"])
        self.assertEqual(rc, 1)
        self.assertIn("clock check failed:", err.getvalue())

        err = io.StringIO()
        with redirect_stderr(err):
            with self.assertRaises(SystemExit) as ctx:
                check_clocks.main(["--image", "a.bin", "--extra", "1"])
        self.assertEqual(ctx.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
