"""Read-only RTTI descriptor, locator, hierarchy and vtable check against SYMBOLS.csv."""
from __future__ import annotations
from array import array
import argparse, csv, re, struct, sys
from pathlib import Path
import pefile
from oracle import BASE, load_image

TAG_RE = re.compile(rb"\.\?A([VU])([!-~]{1,512}?)@@\x00")
COLS = ["kind", "name", "source", "confidence", "type_va", "locator_va",
        "hierarchy_va", "vtable_va", "base_type_va", "string_va", "name_va", "push_va"]
CSV_PATH = Path(__file__).resolve().parents[2] / "Docs" / "native" / "SYMBOLS.csv"

def req(cond: bool, msg: str) -> None:
    if not cond: raise ValueError(msg)

def load_sections(raw: bytes) -> list[tuple[int, int, bool, bytes]]:
    pe = pefile.PE(data=raw, fast_load=True)
    try:
        req(pe.FILE_HEADER.Machine == 0x14C and pe.OPTIONAL_HEADER.Magic == 0x10B
            and pe.OPTIONAL_HEADER.ImageBase == BASE, "expected x86 PE32 at 00400000")
        secs = []
        for s in pe.sections:
            n = min(s.SizeOfRawData, s.Misc_VirtualSize) if s.Misc_VirtualSize else s.SizeOfRawData
            if n > 0:
                req(s.PointerToRawData + n <= len(raw), "section extends past file end")
                va = BASE + s.VirtualAddress
                secs.append((va, va + n, bool(s.Characteristics & 0x20000000),
                             raw[s.PointerToRawData:s.PointerToRawData + n]))
        return secs
    finally:
        pe.close()

def non_exec(secs, va: int, size: int) -> bytes | None:
    return next((d[va - s:va - s + size] for s, e, ex, d in secs if not ex and s <= va and va + size <= e), None)

def in_exec(secs, va: int) -> bool:
    return any(ex and s <= va < e for s, e, ex, _ in secs)

def find_refs(secs, targets: set[int]) -> list[tuple[int, int, int]]:
    hits = []
    for idx, (start, _, _, data) in enumerate(secs):
        for align in range(4):
            end = align + ((len(data) - align) & ~3)
            if end > align:
                words = array("I")
                words.frombytes(data[align:end])
                if sys.byteorder != "little": words.byteswap()
                base = start + align
                hits.extend((base + i * 4, v, idx) for i, v in enumerate(words) if v in targets)
    return hits

def classify(tk: str, raw: str) -> tuple[str, str]:
    body = raw[4:-2]
    if body.startswith("?$"): kind, name = "Template", raw
    elif "@" in body: kind, name = "Nested", "::".join(reversed(re.sub(r"@\?%.*$", "@(local)", body).split("@")))
    else: kind, name = ("Struct" if tk == "U" else "Class"), body
    req("\\" not in name and "/" not in name, "unexpected path in normalized type name")
    return kind, name

def check_chd(secs, chd_va: int, root_td: int, td_set: set[int]):
    chd_b = None if chd_va % 4 else non_exec(secs, chd_va, 16)
    if chd_b is None: return None
    sig, attr, count, arr_va = struct.unpack("<4I", chd_b)
    arr_b = None if (sig or not 1 <= count <= 256 or arr_va % 4) else non_exec(secs, arr_va, 4 * count)
    if arr_b is None: return None
    bcd_vas, chain, ok = struct.unpack(f"<{count}I", arr_b), [], True
    for i, bva in enumerate(bcd_vas):
        bb = None if bva % 4 else non_exec(secs, bva, 24)
        if bb is None: return None
        btd, contained = struct.unpack_from("<2I", bb, 0)
        if btd not in td_set: return None
        ok = ok and (contained == count - 1 - i)
        chain.append(btd)
    return (attr, chain, bcd_vas, ok) if chain[0] == root_td else None

def load_csv(path: Path) -> dict[int, tuple[str, ...]]:
    with path.open("r", encoding="utf-8", newline="") as f:
        rdr = csv.DictReader(f)
        req(rdr.fieldnames == COLS, "unexpected SYMBOLS.csv columns")
        rows = {}
        for r in rdr:
            if r["kind"] == "MethodLabel" and r["source"] == "log string":
                req(not any(r[k] for k in COLS[4:9]), "unexpected RTTI fields in MethodLabel row")
                continue
            req(r["source"] == "RTTI" and r["confidence"] == "high" and not any(r[k] for k in COLS[9:])
                and len(r["type_va"]) == 8 and r["type_va"] == r["type_va"].upper(),
                f"invalid RTTI row metadata at {r['type_va']}")
            td = int(r["type_va"], 16)
            req(td not in rows, f"duplicate CSV type_va {r['type_va']}")
            rows[td] = tuple(r[k] for k in COLS[:9])
    return rows

def verify(image: Path, csv_path: Path) -> None:
    secs = load_sections(load_image(image))
    tds, tags, kinds = {}, {"V": 0, "U": 0}, {"Class": 0, "Struct": 0, "Nested": 0, "Template": 0}
    for idx, (start, _, is_exec, data) in enumerate(secs):
        for m in TAG_RE.finditer(data):
            td = start + m.start() - 8
            req(not is_exec and m.start() >= 8 and td % 4 == 0 and not struct.unpack_from("<I", data, m.start() - 4)[0],
                f"invalid type descriptor header at {td:08X}")
            pvf, tk = struct.unpack_from("<I", data, m.start() - 8)[0], m.group(1).decode("ascii")
            kind, name = classify(tk, m.group(0)[:-1].decode("ascii"))
            tags[tk], kinds[kind], tds[td] = tags[tk] + 1, kinds[kind] + 1, (kind, name, pvf, idx)
    pvfs = {v[2] for v in tds.values()}
    req(bool(tds) and len(pvfs) == 1, "expected one shared type_info vtable")
    ti_vt, td_set, td_secs = next(iter(pvfs)), set(tds), {v[3] for v in tds.values()}

    td_refs, ptr_tds, cols, td_col, loose, bcds = {t: [] for t in tds}, set(), {}, {}, set(), set()
    seen_hdr, filt = 0, {"unaligned": 0, "exec": 0}
    for va, val, idx in find_refs(secs, td_set | {ti_vt}):
        start, _, is_exec, data = secs[idx]
        if val == ti_vt:
            if not is_exec and va % 4 == 0:
                if va in tds: seen_hdr += 1
                elif va - start + 9 <= len(data) and not struct.unpack_from("<I", data, va - start + 4)[0] and data[va - start + 8] == 0x2E:
                    nul = data.find(0, va - start + 8)
                    req(nul >= 0 and data[va - start + 8:nul].startswith(b".P"), f"unaccounted type descriptor at {va:08X}")
                    ptr_tds.add(va)
                else: req(idx not in td_secs, f"unexpected type_info header at {va:08X}")
            continue
        td_refs[val].append((va, idx))
        col_va, o = va - 12, va - 12 - start
        rec = struct.unpack_from("<5I", data, o) if 0 <= o <= len(data) - 20 else None
        cand = rec is not None and rec[0] == 0 and non_exec(secs, rec[4], 16) is not None
        info = check_chd(secs, rec[4], val, td_set) if cand else None
        if is_exec or va % 4:
            req(info is None, f"unaligned or executable locator candidate at {col_va:08X}")
            filt["exec" if is_exec else "unaligned"] += 1
        elif cand:
            if info is None: loose.add(col_va)
            else:
                attr, chain, bvas, ok = info
                req(not (rec[1] or rec[2] or attr) and ok and val not in td_col, f"complex or duplicate locator at {col_va:08X}")
                td_col[val], cols[col_va] = col_va, (val, rec[4], chain)
                bcds.update(bvas)
    req(seen_hdr == len(tds), "type_info header scan disagreed with tag scan")

    col_sites, all_tds = {c: [] for c in cols}, td_set | ptr_tds
    for va, val, idx in find_refs(secs, set(cols) | loose | ptr_tds):
        start, _, is_exec, data = secs[idx]
        if val in ptr_tds:
            o = va - 12 - start
            if 0 <= o <= len(data) - 20:
                sig, _, _, _, chd_va = struct.unpack_from("<5I", data, o)
                req(bool(sig) or check_chd(secs, chd_va, val, all_tds) is None, f"unexpected locator for pointer descriptor {val:08X}")
            continue
        o = va + 4 - start
        fn = struct.unpack_from("<I", data, o)[0] if o + 4 <= len(data) else None
        code_ok = fn is not None and in_exec(secs, fn)
        if val in loose: req(is_exec or bool(va % 4) or not code_ok, f"unmapped table referencing malformed locator {val:08X}")
        elif is_exec or va % 4:
            req(is_exec or not code_ok, f"unaligned vtable reference to locator {val:08X}")
            filt["exec" if is_exec else "unaligned"] += 1
        else:
            req(code_ok, f"non-code first slot for locator {val:08X}")
            col_sites[val].append(va + 4)

    vt_by_td, parents, in_base = {}, {}, set()
    for cva, (td, _, chain) in cols.items():
        req(len(col_sites[cva]) == 1, f"missing or ambiguous vtable ref for locator {cva:08X}")
        vt_by_td[td] = col_sites[cva][0]
        in_base.update(chain)
        for ch, pa in zip(chain, chain[1:]):
            req(ch not in parents or parents[ch] == pa, f"conflicting parent edge for {ch:08X}")
            parents[ch] = pa
    ti_tds = [t for t, v in tds.items() if v[1] == "type_info"]
    req(len(ti_tds) == 1 and vt_by_td.get(ti_tds[0]) == ti_vt, "type_info vtable mismatch")

    fmt = lambda v: f"{v:08X}" if v is not None else ""
    csv_rows = load_csv(csv_path)
    actual = {t: (tds[t][0], tds[t][1], "RTTI", "high", fmt(t), fmt(td_col.get(t)),
                  fmt(cols[td_col[t]][1] if t in td_col else None), fmt(vt_by_td.get(t)), fmt(parents.get(t)))
              for t in sorted(tds)}
    req(set(actual) == set(csv_rows) and all(csv_rows[t] == actual[t] for t in actual), "RTTI inventory mismatch with SYMBOLS.csv")

    unres = [t for t in sorted(tds) if t not in td_col]
    base_only = [t for t in unres if t in in_base]
    print(f"rtti_coverage descriptors={len(tds)} class_tags={tags['V']} struct_tags={tags['U']} "
          f"Class={kinds['Class']} Struct={kinds['Struct']} Nested={kinds['Nested']} Template={kinds['Template']} "
          f"pointer_excluded={len(ptr_tds)} linked={len(cols)} unresolved={len(unres)} "
          f"base_only={len(base_only)} unlinked={len(unres) - len(base_only)} parent_edges={len(parents)} "
          f"filtered_unaligned={filt['unaligned']} filtered_exec={filt['exec']}")
    for t in unres:
        cat = "base-only" if t in in_base else "unlinked"
        b = sum(rva in bcds for rva, _ in td_refs[t])
        c = sum(rva not in bcds and secs[i][2] for rva, i in td_refs[t])
        u = sum(rva not in bcds and not secs[i][2] and bool(rva % 4) for rva, i in td_refs[t])
        print(f"unresolved {cat} {t:08X} {tds[t][1]} bcd_refs={b} other_data_refs={len(td_refs[t]) - b - c - u} code_refs={c} unaligned_data_refs={u}")

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--image", type=Path, required=True)
    try: verify(ap.parse_args().image, CSV_PATH)
    except (OSError, ValueError, pefile.PEFormatError, struct.error, csv.Error) as err:
        print(f"rtti check failed: {err}", file=sys.stderr)
        return 1
    return 0

if __name__ == "__main__": sys.exit(main())
