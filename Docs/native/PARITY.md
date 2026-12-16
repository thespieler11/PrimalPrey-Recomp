# Offline vector parity and gated verification | 1.0.0.1

Release Win32 and x64 builds using MSVC 19.44.35230.0 in Visual Studio 17 2022 passed CTest on 2026-12-15 (14/14 each) and progressed on 2026-12-16 through 18/18, 19/19, 22/22 and, after repairing a single x64 `motion_compare` failure on run 28, 24/24 on each architecture with `installed_assets` excluded. The three address checks also passed in [Test-NativeEvidence.ps1](../../Tools/native/Test-NativeEvidence.ps1) on 2026-12-15. All passing CTest runs recorded 22 clock fixture checks, 26/26 intact register call sites and 68/68 bit-exact vector comparisons for each helper per architecture. From run 20 onward `rtti_coverage` passed on both architectures, from run 24 onward `start_height_compare` matched 256/256 cases per architecture, and in runs 29 and 31 `motion_compare` matched 216/216 post-conversion cases per architecture. `PreyNative` was built and never run, and no other viewer or game runs occurred.

| Proposed operation | Entry VA | End VA, exclusive | Dispatch assignment VA | Cell VA | Win32 / x64 comparisons |
| --- | --- | --- | --- | --- | --- |
| Subtract two vectors | 005BB470 | 005BB48B | 005BA02F | 0079E0B4 | 68/68 bit-exact / 68/68 bit-exact |
| Scale a vector | 005BB650 | 005BB66E | 005BA043 | 0079E0BC | 68/68 bit-exact / 68/68 bit-exact |
| Transform one point | 005BB840 | 005BB88D | 005BA057 | 0079E0C4 | 68/68 bit-exact / 68/68 bit-exact |

## Measured totals and boundaries

- Every numbered run on 2026-12-15 and 2026-12-16 ran under the host guard with `NOT_GAMING`, idle at least 5 minutes, `ACQUIRED`, hidden `BelowNormal` priority, `-j 8` for builds and tests, and `RELEASED` in `finally`. CTest never included the viewer, and no captures, GPU activity or saved-data writes occurred.
- The scratch image SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278` was verified before each use.
- The 2026-12-15 PPV1 fixture files had SHA-256 `AFC06DB5D3AC59624BF600CB2DAE75955A61BC8988F6AF4EAAB7516281A3A5A5`.
- On 2026-12-15 the 14/14 Release suites covered `core_synthetic`, `sss_synthetic`, `sss_corpus`, `wave_synthetic`, `wave_corpus`, `motion_synthetic`, `motion_corpus`, `saves_synthetic` (invented data only), `catalog_corpus`, `zone_corpus` (3 maps), `clocks_synthetic`, `clock_sites`, `oracle_vectors` and `oracle_compare` using manifest-verified private copies where corpus-backed. These establish reader and isolated vector-helper results only, not x87 parity, collision, ground height, visual output, save writes or gameplay.
- On 2026-12-16 the 18/18 Release suites (runs 14 and 17) added the four model checks committed in `71e17db` (`bounds_synthetic`, `frame_metadata_synthetic`, `bounds_corpus` and `frame_metadata_corpus`) using `PREY_MODEL_ROOT`. The private model corpus measured 113 models, 2,639 frames, 240 clips, 733,697 frame vertices, 2,919 keys and no nonpositive durations. Group bytes measured 284 zero, 6,920 one and 719 other, with 15 models varying and group-state interpretation still unverified.
- On 2026-12-16 the 19/19 Release suites (runs 20 and 22, reusing Release builds 13 and 16 because only a Python test was added in `12b6da8`) verified `rtti_coverage` in [RTTI-CHECK.md](RTTI-CHECK.md). The checker confirmed [SYMBOLS.csv](SYMBOLS.csv) matches 362 descriptors across 329 linked tables, 326 immediate parent edges, 30 base-only types and 3 other types with no local table (`005ED3A0` exception, `005F1A48` `std::logic_error`, `005F1A68` `std::out_of_range`), with 9 pointer descriptors excluded. This does not establish external vtables, stripped entries or completeness of custom RNGs, and module independence from the PowerShell exporter is static.
- On 2026-12-16 the 22/22 Release suites (runs 24 and 26, commit `fb429df`) added `start_height_synthetic`, `start_height_vectors` and `start_height_compare` documented in [ZON-SPEC.md](ZON-SPEC.md). Both architectures reproduced `004050B8` first Y selection after `00405DB4` across 256/256 bit-exact XYZ values and write counts, with `PPS1` fixture SHA-256 `F4C7C63B54A81E254DB7B4BA2234AE0FAEC14AC8BF66F22471D8EEABDD749D92` on both architectures. Query layer generation at `004E84A0` remains unknown, and no grounded or camera height is claimed.
- On 2026-12-16 run 28 failed 1 of 24 x64 tests (`motion_compare`, exit 8, `Unhandled CPU exception (UC_ERR_EXCEPTION)`) with no motion parity result and Win32 not yet built. After a Python-only oracle repair in `3b70b95` using explicit stops before either verified branch successor with original instructions and unchanged C++ code, fixture and expectations, runs 29 and 31 passed 24/24 on both architectures. Both matched 216/216 bit-exact post-conversion motion cases (`pair01=96`, `pair23=48`, `pair45=48`, `pair67=24`) covering original decisions `0044E9DE`, `0044EAB4`, `0044EB22` and x87 math `0044EB92` through `0044EBB3` exclusive, with `PPM1` fixture SHA-256 `9A1EC7F1EBEB93A488536B54BC8B53C0CA0670DF52E0371BF68DC3DA7EE64466` on both architectures. Tokenizer, `atof`, selector helper `00451350`, caller divisions by 100, live x87 runtime configuration and all other physics bounds in [PHYSICS.md](PHYSICS.md) remain unverified.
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

Recorded runs (IDs 01 through 11 on 2026-12-15, IDs 12 through 31 on 2026-12-16)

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
| 18 | 2026-12-16 | x64 | trace | `trc(4fed31:52 500cba:51 4fec52:df 500bec:ee)` | 0 | 0.15 | RELEASED | Read-only Capstone check, observed 004FED4E/004FED71 and 00500CDA/00500CFD, no test count |
| 19 | 2026-12-16 | x64 | configure | `cfg16(x64)` | 0 | 0.48 | RELEASED | Added `rtti_coverage` from `12b6da8`, reused Release build 13 |
| 20 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.57 | RELEASED | Release 19/19 passed, 0 failed, `rtti_coverage` 362 descriptors / 329 tables / 326 edges, 68/68 x3, 26/26 clocks |
| 21 | 2026-12-16 | Win32 | configure | `cfg16(Win32)` | 0 | 0.56 | RELEASED | Added `rtti_coverage` from `12b6da8`, reused Release build 16 |
| 22 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.63 | RELEASED | Release 19/19 passed, 0 failed, `rtti_coverage` 362 descriptors / 329 tables / 326 edges, 68/68 x3, 26/26 clocks |
| 23 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.59 | RELEASED | Release build with `fb429df` start-height targets, `PreyNative` not run |
| 24 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.74 | RELEASED | Release 22/22 passed, 0 failed, start height 256/256 bit-exact XYZ and writes, 68/68 x3, 26/26 clocks, RTTI |
| 25 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.36 | RELEASED | Release build with `fb429df` start-height targets, `PreyNative` not run |
| 26 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.06 | RELEASED | Release 22/22 passed, 0 failed, start height 256/256 bit-exact XYZ and writes, 68/68 x3, 26/26 clocks, RTTI |
| 27 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 2.03 | RELEASED | Release build with motion fixture target, `PreyNative` not run |
| 28 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 0.60 | RELEASED | Release 23/24 passed, 1 failed (`motion_compare` `Unhandled CPU exception (UC_ERR_EXCEPTION)`), no motion parity, prior checks passed |
| 29 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.47 | RELEASED | Release retry after Python-only oracle repair `3b70b95`, 24/24 passed, 0 failed, 216/216 motion bit-exact, 256/256 start height, 68/68 x3, 26/26 clocks, RTTI |
| 30 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 2.23 | RELEASED | Release build with `3b70b95` motion fixture target, `PreyNative` not run |
| 31 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.49 | RELEASED | Release 24/24 passed, 0 failed, 216/216 motion bit-exact, 256/256 start height, 68/68 x3, 26/26 clocks, RTTI |

Aborted attempts and retries

- On 2026-12-15 run 01 generated the x64 build directory, but the launcher lost the exit code, so run 02 repeated the configure cleanly.
- On 2026-12-15 preflight for the first x64 CTest blocked before launch because the guard script parsed multiple CMake configs, after which the private runner was corrected and run 04 launched safely.
- On 2026-12-15 a proposed later read-only probe was blocked pre-launch by fresh input and did not start.
- On 2026-12-16 run 28 failed `motion_compare` with exit 8 (`Unhandled CPU exception (UC_ERR_EXCEPTION)`) before any Win32 motion build started, and run 29 retried cleanly after the Python-only repair in `3b70b95`.
- Only the 31 numbered launches above count as verification runs. Authoring delegation jobs are tracked separately in [STATUS.md](STATUS.md).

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
