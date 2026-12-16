# Offline vector parity and gated verification | 1.0.0.1

Release Win32 and x64 builds using MSVC 19.44.35230.0 in Visual Studio 17 2022 passed CTest on 2026-12-15 (14/14 each) and 2026-12-16 (18/18 each) with `installed_assets` excluded. The three address checks also passed in [Test-NativeEvidence.ps1](../../Tools/native/Test-NativeEvidence.ps1) on 2026-12-15. All four CTest runs recorded 22 clock fixture checks, 26/26 intact register call sites and 68/68 bit-exact vector comparisons for each helper per architecture. `PreyNative` was built and never run, and no other viewer or game runs occurred. The new `rtti_coverage` check documented in [RTTI-CHECK.md](RTTI-CHECK.md) is not included in the runs below and remains unrun.

| Proposed operation | Entry VA | End VA, exclusive | Dispatch assignment VA | Cell VA | Win32 / x64 comparisons |
| --- | --- | --- | --- | --- | --- |
| Subtract two vectors | 005BB470 | 005BB48B | 005BA02F | 0079E0B4 | 68/68 bit-exact / 68/68 bit-exact |
| Scale a vector | 005BB650 | 005BB66E | 005BA043 | 0079E0BC | 68/68 bit-exact / 68/68 bit-exact |
| Transform one point | 005BB840 | 005BB88D | 005BA057 | 0079E0C4 | 68/68 bit-exact / 68/68 bit-exact |

## Measured totals and boundaries

- Every command on 2026-12-15 and 2026-12-16 ran under the host guard with `NOT_GAMING`, idle at least 5, `ACQUIRED` and `RELEASED` in `finally`.
- The scratch image SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278` was verified before each use.
- The 2026-12-15 PPV1 fixture files had SHA-256 `AFC06DB5D3AC59624BF600CB2DAE75955A61BC8988F6AF4EAAB7516281A3A5A5`.
- On 2026-12-15 the 14/14 Release suites covered `core_synthetic`, `sss_synthetic`, `sss_corpus`, `wave_synthetic`, `wave_corpus`, `motion_synthetic`, `motion_corpus`, `saves_synthetic` (invented data only), `catalog_corpus`, `zone_corpus` (3 maps), `clocks_synthetic`, `clock_sites`, `oracle_vectors` and `oracle_compare` using manifest-verified private copies where corpus-backed. These establish reader and isolated vector-helper results only, not x87 parity, collision, ground height, visual output, save writes or gameplay.
- On 2026-12-16 the 18/18 Release suites added the four model checks committed in `71e17db` (`bounds_synthetic`, `frame_metadata_synthetic`, `bounds_corpus` and `frame_metadata_corpus`). The private model corpus measured 113 models, 2,639 frames, 240 clips, 733,697 frame vertices, 2,919 keys and no nonpositive durations. Group bytes measured 284 zero, 6,920 one and 719 other, with 15 models varying and group-state interpretation still unverified.
- Private logs reside outside the repository at `H:\PP-scratch\native\verify-1215\{id}-{arch}-{action}.{run,out,err}`.

## Command key and recorded runs

Literal expansion variables

| Variable | Literal value |
| --- | --- |
| `$CMAKE` | `"C:\Program Files\CMake\bin\cmake.exe"` |
| `$CTEST` | `"C:\Program Files\CMake\bin\ctest.exe"` |
| `$PY` | `"C:\Program Files\Python311\python.exe"` |
| `$PYF` | `"C:/Program Files/Python311/python.exe"` |
| `$SRC` | `H:/PP-lanes/native/Native` |
| `$DIR` | `H:/PP-scratch/native/verify-1215` |
| `$IMG` | `H:/PP-scratch/native/original-1.0.0.1.bin` |
| `$CORP` | `H:/PP-scratch/native/verify-1215/corpus` |

Command templates

| Key | Expansion |
| --- | --- |
| `cfg15(A)` | `$CMAKE -S $SRC -B $DIR/A -G "Visual Studio 17 2022" -A A -DBUILD_TESTING=ON -DPREY_BUILD_VIEWER=ON -DPython3_EXECUTABLE=$PYF -DPREY_ORACLE_IMAGE=$IMG -DPREY_SSS_ROOT=$CORP/scripts -DPREY_WAVE_ROOT=$CORP/audio -DPREY_CATALOG=$CORP/catalog/Dino.cat -DPREY_ZONE_ROOT=$CORP/zones` |
| `cfg16(A)` | `cfg15(A) -DPREY_MODEL_ROOT=$CORP/models` |
| `bld(A)` | `$CMAKE --build $DIR/A --config Release -j 8 -- /nodeReuse:false` |
| `tst(A)` | `$CTEST --test-dir $DIR/A -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V` |
| `trc(ARGS)` | `$PY -B $DIR/probe.py ARGS` |

Recorded runs (IDs 01 through 11 on 2026-12-15, IDs 12 through 17 on 2026-12-16)

| ID | Date | Arch | Action | Command | Exit | Elapsed s | Guard | Result |
| --- | --- | --- | --- | --- | --- | ---: | --- | --- |
| 01 | 2026-12-15 | x64 | configure | `cfg15(x64)` | empty | 2.78 | RELEASED | Generated x64 tree, launcher lost exit code, repeated as 02 |
| 02 | 2026-12-15 | x64 | configure | `cfg15(x64)` | 0 | 0.45 | RELEASED | Clean repeat configure |
| 03 | 2026-12-15 | x64 | build | `bld(x64)` | 0 | 7.86 | RELEASED | Release MSVC 19.44.35230.0 VS17, PreyNative built never run |
| 04 | 2026-12-15 | x64 | test | `tst(x64)` | 0 | 1.19 | RELEASED | 14/14 passed, 0 failed, 68/68 bit-exact x3, 22 clock fixtures, 26/26 sites |
| 05 | 2026-12-15 | Win32 | configure | `cfg15(Win32)` | 0 | 2.13 | RELEASED | Clean configure |
| 06 | 2026-12-15 | Win32 | build | `bld(Win32)` | 0 | 7.96 | RELEASED | Release MSVC 19.44.35230.0 VS17, PreyNative built never run |
| 07 | 2026-12-15 | Win32 | test | `tst(Win32)` | 0 | 1.31 | RELEASED | 14/14 passed, 0 failed, 68/68 bit-exact x3, 22 clock fixtures, 26/26 sites |
| 08 | 2026-12-15 | x64 | trace | `trc(47904f:f0 472c81:125)` | 0 | 0.16 | RELEASED | Read-only Capstone check, position caller, no pass/fail totals |
| 09 | 2026-12-15 | x64 | trace | `trc(405cd6:160 426f72:18a 451350:70 44eb92:48)` | 0 | 0.16 | RELEASED | Read-only Capstone check, selection calls, no pass/fail totals |
| 10 | 2026-12-15 | x64 | trace | `trc(419f80:28 44e875:33e 4050b8:3a0 403c99:2d2 405458:220)` | 0 | 0.16 | RELEASED | Read-only Capstone check, height branches and motion, no pass/fail totals |
| 11 | 2026-12-15 | x64 | trace | `trc(403140:88 403f6b:24 405165:3f 4e84a0:d0 59ad0e:6 472fdb:1e)` | 0 | 0.16 | RELEASED | Read-only Capstone check, getters and slot, no pass/fail totals |
| 12 | 2026-12-16 | x64 | configure | `cfg16(x64)` | 0 | 0.99 | RELEASED | Added PREY_MODEL_ROOT |
| 13 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 6.98 | RELEASED | Release MSVC 19.44.35230.0 VS17, includes commit 71e17db model tests |
| 14 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.55 | RELEASED | 18/18 passed, 0 failed, 4 model checks plus 68/68 x3 and clock checks |
| 15 | 2026-12-16 | Win32 | configure | `cfg16(Win32)` | 0 | 0.44 | RELEASED | Added PREY_MODEL_ROOT |
| 16 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 7 | RELEASED | Release MSVC 19.44.35230.0 VS17, includes commit 71e17db model tests |
| 17 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.78 | RELEASED | 18/18 passed, 0 failed, 4 model checks plus 68/68 x3 and clock checks |

Aborted attempts

- On 2026-12-15 run 01 generated the x64 build directory, but the launcher lost the exit code, so run 02 repeated the configure cleanly.
- On 2026-12-15 a proposed later read-only probe was blocked pre-launch by fresh input and did not start.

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
