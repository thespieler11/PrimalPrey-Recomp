# Offline vector parity | 1.0.0.1

**No parity pass has been recorded.** The three address checks passed in [Test-NativeEvidence.ps1](../../Tools/native/Test-NativeEvidence.ps1) on 2026-12-15. Compilation, Capstone decoding, Unicorn execution and comparison remain queued. This is a static checkpoint.

| Proposed operation | Entry VA | End VA, exclusive | Dispatch assignment VA | Cell VA | x86 / x64 comparisons |
| --- | --- | --- | --- | --- | --- |
| Subtract two vectors | 005BB470 | 005BB48B | 005BA02F | 0079E0B4 | pending / pending |
| Scale a vector | 005BB650 | 005BB66E | 005BA043 | 0079E0BC | pending / pending |
| Transform one point | 005BB840 | 005BB88D | 005BA057 | 0079E0C4 | pending / pending |

## What is being compared

The table uses preferred addresses at 00400000. The operations are interpretations of the selected SSE helpers, not original symbol names. The [prior SSE dispatch analysis](../stability/clip_axis.py) identifies the cells. The image check compares every entry and cell to the two immediate operands at its assignment and checks a four-byte argument cleanup at each return.

The proposed calling convention is a destination in ECX, first input in EDX and one stack argument. The argument is a second vector pointer, a binary32 scalar by value or a four-row matrix pointer respectively. The first two helpers may load four lanes. The runner supplies a zero fourth lane without reading beyond a native Point. Only the three written components are compared. The point transform pairs the first two products at 005BB876, the third product and translation at 005BB879 and the two partial sums at 005BB87C.

[PreyOracleVectors](../../Native/tests/oracle_vectors.cpp) links the same static core as the viewer. It writes an ASCII PPV1 tag followed by 68 records of 32 little-endian binary32 words each. Each record holds two XYZ vectors, one scalar, 16 matrix elements and three XYZ results. No structure padding or original data is serialized. Cases cover zero, signed zero, a nonsymmetric affine transform, cancellation and 64 deterministic finite inputs.

[The Python runner](../../Tools/native/oracle.py) verifies the SHA-256 of the same byte buffer it parses. It reads only the declared file ranges for execution, checks instruction bounds and uses a fresh 32-bit emulator per helper. Only the selected code is executable. Synthetic input, output and the stack are separate. A return sentinel, stack cleanup, output guards and a 48-instruction limit constrain each call. The tolerance is zero bits across all 12 output bytes. The first mismatch fails the test with the helper, case index and both synthetic results. No save, renderer or OS import is needed.

## Reproduction on a cleared host

- For static verification, pass an explicit private .bin copy to `Tools/native/Test-NativeEvidence.ps1 -ScratchImage <copy>`. The two Export scripts accept the same argument and a read-only `-Check` option.
- Configure [Native](../../Native/README.md) with `-DPREY_ORACLE_IMAGE=<absolute scratch .bin path>`. Use a separate build directory per architecture. The opt-in test needs Python 3.9 or newer with pefile, Capstone and Unicorn. The CMake core and synthetic tests have no Python dependency by default.
- On a cleared build host, build and select `ctest --test-dir <build> -C Release -R "^(core_synthetic|oracle_compare)$" --output-on-failure`. CTest includes the `oracle_vectors` fixture setup. Keep all outputs in the private build tree. Do not record a pass without both the C++ build and the per-helper totals. A Mac host can exercise the portable core against the x86 image if it already has an authorized private copy. Windows Win32 and x64 builds require separate verification.
- The Windows `installed_assets` test launches the viewer in verification mode, separately from the portable tests. The EVE hold and guard apply. No launch is scheduled here.
