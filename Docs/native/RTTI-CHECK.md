# Independent RTTI coverage check

[check_rtti.py](../../Tools/native/check_rtti.py) provides a read-only static check of the pinned x86 1.0.0.1 image at preferred base 00400000 against [SYMBOLS.csv](SYMBOLS.csv). It is wired as the `rtti_coverage` CTest inside `if(PREY_ORACLE_IMAGE)` in [CMakeLists.txt](../../Native/CMakeLists.txt) and runs with Python `-B`.

## Approach

- Reuses `load_image` from [oracle.py](../../Tools/native/oracle.py) to enforce the private `.bin` suffix, size and SHA-256 hash gate before parsing PE32 sections with `pefile`.
- Inventories initialized bytes across every backed PE section without `.rdata` or `.data` bounds assumptions.
- Scans class and struct tags independently of `type_info` descriptor headers, verifies zero spare words and one shared `type_info` vtable pointer, and excludes pointer descriptors.
- Indexes all 32-bit absolute pointer references across all four byte alignments in linear passes, explicitly filtering executable and unaligned non-locator hits while failing if any unaligned, executable, non-primary, duplicate or malformed locator appears to back a table.
- Follows complete object locator to class hierarchy descriptor, base array and base descriptors, checking root agreement, descending contained-base counts, immediate parent edges and executable first-slot targets.
- Compares every descriptor VA, normalized kind and name, source, confidence, locator, hierarchy, first slot and parent edge exactly against [SYMBOLS.csv](SYMBOLS.csv), and reports aggregate counts plus unresolved base-only and unlinked entries with reference categories only.

## Caveats

- Static file inspection only. No code executes, and no runtime dispatch, virtual call site or object layout is tested.
- Covers local MSVC RTTI tables present in the pinned image. It does not measure vtable lengths, locate tables without RTTI, recover stripped types or infer external DLL vtable addresses.
- No pass is claimed here until the test runs under CTest on Win32 and x64.
