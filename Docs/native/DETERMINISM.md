# Clocks and random sources | static survey

[The address list](CLOCK-RNG.csv) uses x86 virtual addresses for 1.0.0.1 at image base 00400000. Each row names a single site. Its IAT column gives the imported pointer address. No program was launched.

## Measured file evidence

[Export-NativeClocks.ps1](../../Tools/native/Export-NativeClocks.ps1) resolves named imports from the PE and scans the executable portions of both .text and TEXT. It classifies every reference to the selected slots. A separate whole-image count of each direct call pattern agrees. The 259 rows include calls, loads, jumps and counter reads. Adding those categories together would double-count some uses.

| Named source | IAT | Direct call patterns | Loads | Register call candidates | Import jumps |
| --- | --- | ---: | ---: | ---: | ---: |
| GetTickCount | 005C0084 | 123 | 9 | 19 | 1 |
| timeGetTime | 005C0A30 | 5 | 0 | 0 | 1 |
| GetSystemTime | 005C00CC | 1 | 0 | 0 | 1 |
| GetCaretBlinkTime | 005C0980 | 6 | 0 | 0 | 1 |
| time | 005C07D4 | 5 | 0 | 0 | 1 |
| srand | 005C07D8 | 6 | 0 | 0 | 1 |
| rand | 005C07B0 | 65 | 2 | 7 | 1 |

- The roadmap's count of 63 GetTickCount sites was not reproduced. There are 123 matches for the six-byte direct form alone, starting at 0041D2C9. Register calls are a separate question. The named import table has no QueryPerformanceCounter or QueryPerformanceFrequency entry.
- The five timeGetTime sites are 0050A6CB, 0050ABA9, 005B82AF, 005B82B8 and 005B82D8. GetSystemTime has one direct match at 00579598. GetCaretBlinkTime returns a UI setting and is kept separate from elapsed time.
- There are four RDTSC candidates. At 005B82D0 and 005B82F2 the counters follow CPUID. The timeGetTime call at 005B82D8 lies between them. The read at 005BD727 stores a pair through the pointer loaded at 005BD6F1. The dispatcher at 005BD748 reads 007AEB08 and the target constant at 005BD730 is 005BD74E, the second pair read. Other byte matches at 0045008D and 00577BEF are inside relative calls targeting 004031A0 and 0059AD02.
- No 32-bit literals for 214013, 2531011, 1664525, 1013904223 or 1103515245 were found in either code section. Both hits for 16807 at 00412735 and 0058FDE5 are relative call displacements. This is a limited screen for familiar linear congruential constants. A custom generator remains possible.

## Static interpretation to test

The GetTickCount call at 0045D4E7 and the log reference at 0045D53F are in the same candidate update routine. On the subtraction path, 0045D51B uses 0070EDC0 as the previous tick. The unsigned comparison at 0045D524 and branch at 0045D52B leave deltas from 0 through 1000 unchanged. The assignment at 0045D54F substitutes 100 for a larger delta. The call at 0045D55D targets 0045D392, followed by a store to 0070EDC0 at 0045D565. A different path stores the reading minus one at 0045D509. The branch condition selecting that path has no tested semantic name yet.

Five seed sites follow time calls with a zero argument. Each intervening call targets 0059B008, an import jump through MSVCRT.dll _chkesp at 005C07F8. Each sequence then pushes EAX. This suggests wall-clock seeds. Preservation of the return value across the imported helper still needs a trace.

| time | srand |
| --- | --- |
| 004036DE | 004036F1 |
| 0047AED2 | 0047AEE5 |
| 0047AF54 | 0047AF67 |
| 0047B075 | 0047B088 |
| 0048BF96 | 0048BFA9 |

The sixth srand at 004F6CE9 follows a stack-derived value loaded at 004F6CAE and pushed at 004F6CDA. Treat it as a separate seed path until its caller is established. Two nearby rand pointer loads are at 004F6D5E and 004F6E19.

## Register paths

[Test-NativeEvidence.ps1](../../Tools/native/Test-NativeEvidence.ps1) checked instruction lengths and destination registers between each of the 11 loads and its first candidate. These short paths contain no intervening calls. Ten are straight-line and one falls through the conditional branch at 00589146. The branch taken in a live run is unknown.

| Source | Load VA to first call VA |
| --- | --- |
| rand | 004F6D5E to 004F6D64, 004F6E19 to 004F6E3B |
| GetTickCount | 005263EB to 005263F6, 00569E03 to 00569E13, 00569EAA to 00569EB0 |
| GetTickCount | 0056DB56 to 0056DB6A, 0056DF79 to 0056DF87, 0056EBB4 to 0056EBC6 |
| GetTickCount | 0056EBF4 to 0056EC0B, 0056EC2B to 0056EC39, 00589137 to 00589148 |

The [Capstone checker](../../Tools/native/check_clocks.py) passed on 2026-12-15 in gated Release CTest runs (`-E "^installed_assets$"`) across separate private x64 and Win32 build trees and re-passed through 2026-12-16 runs 56 and 58 (35/35 suites), recording 22 clock fixture checks in `clocks_synthetic` and 26/26 intact call sites in `clock_sites` against the approved pinned scratch image. The PowerShell check compares its 11 window declarations with the exporter. With `PREY_ORACLE_IMAGE` configured, `clocks_synthetic` runs the in-memory fixture suite and `clock_sites` reads the pinned image. They require Python 3.9+, pefile and Capstone. Under the host guard, a standalone invocation runs `python -B Tools/native/check_clocks.py --image <scratch.bin>`.

The checker reports intact, redefined, ambiguous or unresolved within the bounded paths it can follow. Calls are assumed to preserve nonvolatile registers. Indirect jumps, out-of-window branches and undecodable instructions terminate a path. An intact result only covers paths traced from that load. It cannot rule out other entries, reconstruct spill slots or prove execution.

## Elapsed-tick parity check

[check_ticks.py](../../Tools/native/check_ticks.py) compares `pp::elapsedTicks` against two isolated code spans from the hash-pinned 1.0.0.1 image (`0045D518` to `0045D53F` and `0045D54F` to `0045D559`).

- Span isolation and excluded log block. Unicorn runs both spans on a read-execute code page with synthetic read-only `0070EDC0` and read-write stack pages, starting at `0045D518` and stopping at `0045D559`. The intervening log range (`0045D53F` to `0045D54F`) is excluded, kept filled with `0xCC` trap bytes, and never decoded or executed because the guard path jumps unconditionally from `0045D53D` to `0045D54F`.
- Structural and runtime guards. Before execution, [check_ticks.py](../../Tools/native/check_ticks.py) checks PE executable section bounds, contiguous instruction decoding, exact span instruction addresses, allowlisted instruction classes, absence of calls, returns, imports, or indirect jumps, and exact branch destinations at `0045D52B` (`0045D556`), `0045D534` (`0045D53F`), and `0045D53D` (`0045D54F`). Runtime hooks check exact address traces, the single 4-byte read from `0070EDC0`, stack slot reads and writes, register preservation, and page integrity.
- Fixture matrix and scope. With `PREY_ORACLE_IMAGE` configured, CTest `tick_vectors` runs [tick_vectors.cpp](../../Native/tests/tick_vectors.cpp) to emit `tick-vectors.bin` (`PPT1`, version 1, 144 records) and `tick_compare` runs [check_ticks.py](../../Tools/native/check_ticks.py) against it. The comparator requires the exact 12x12 Cartesian matrix of `previous` bases (`0`, `1`, `12345`, `0x12345678`, `0x7FFFFF00`, `0x7FFFFFFF`, `0x80000000`, `0x89ABCDEF`, `0xFFFFFC17`, `0xFFFFFC18`, `0xFFFFFFF0`, `0xFFFFFFFF`) and deltas (`0`, `1`, `16`, `99`, `100`, `999`, `1000`, `1001`, `1002`, `0x7FFFFFFF`, `0x80000000`, `0xFFFFFFFF`), with wrapped and unwrapped cases for every nonzero delta. Clock acquisition (`0045D4E7`), first-update initialization (`0045D503` to `0045D516`), and post-clamp updates (`0045D559` onward, including `0045D392` and the `0070EDC0` store at `0045D565`) remain outside `pp::elapsedTicks`.
- Measured gated results. On 2026-12-16 in commit `4d531a2`, `tick_vectors` and `tick_compare` passed on Release x64 and Win32 in runs 42 and 44 (29/29 suites, recorded in [PARITY.md](PARITY.md)) and re-passed through runs 56 and 58 (35/35 suites). Both architectures produced identical `PPT1` fixtures with SHA-256 `FA58F2D63F69EF6B0B99D99BD7F5CA507B3B04BF6AB1A279FF3A5EF51B5C5F82` and matched the original spans `0045D518..0045D53F` and `0045D54F..0045D559` exclusive across 144/144 bit-exact cases each, covering 84 pass-through cases (12 wrapped, 72 unwrapped) and 60 clamped cases (30 wrapped, 30 unwrapped), for 42 wrapped and 102 unwrapped total including the 1000 and 1001 boundaries. Live clock acquisition and first-update initialization remain outside this check.

## Open checks

Dynamic lookups, ordinal imports, library-internal clocks and nonstandard generators are outside this inventory, and no custom RNG completeness is claimed. Record time calls, seeds and draw order separately before attempting a deterministic replay. Elapsed-time subtraction, the equality boundary at 1000, the first clamped delta at 1001 and unsigned tick wrap matched 144/144 bit-exact cases in gated Release x64 and Win32 runs (`tick_vectors` and `tick_compare`, runs 42 and 44 onward), while live time acquisition, the first-update initialization path at 0045D503 through 0045D516 and downstream consumers of 0045D392 remain outside `pp::elapsedTicks`.
