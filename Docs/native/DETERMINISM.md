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

Five seed sites immediately follow time calls with the same intervening call to 0059B008 and a push of the returned register. This suggests wall-clock seeds. Whether that register is preserved still needs a trace.

| time | srand |
| --- | --- |
| 004036DE | 004036F1 |
| 0047AED2 | 0047AEE5 |
| 0047AF54 | 0047AF67 |
| 0047B075 | 0047B088 |
| 0048BF96 | 0048BFA9 |

The sixth srand at 004F6CE9 follows a stack-derived value loaded at 004F6CAE and pushed at 004F6CDA. Treat it as a separate seed path until its caller is established. Two nearby rand pointer loads are at 004F6D5E and 004F6E19.

## Open checks

The register candidates use matching register numbers in bounded ranges after each load. Control flow, register redefinitions, instruction boundaries and actual calls still need independent checks. Dynamic lookups, ordinal imports, library-internal clocks and nonstandard generators are outside this inventory. Record time calls, seeds and draw order separately before attempting a deterministic replay. Test the equality boundary at 1000, the first clamped delta at 1001 and unsigned tick wrap.
