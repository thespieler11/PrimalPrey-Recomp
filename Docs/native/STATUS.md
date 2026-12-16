# pp-native | 2026-12-16 | lane/native

Checkpoint at 09:39 CT. All measured data below was supplied by Codex from gated headless runs. All program VAs use preferred image base 00400000 and the hash-pinned private 1.0.0.1 image SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`.

## Verified

- Repository started clean on `lane/native` with local `main` `f9cdcef` already integrated, aside from the 7 recovered files integrated in `71e17db`. No remote exists and no fetch of `9133816` occurred.
- Every numbered run (01 through 31) executed under the host guard with `NOT_GAMING`, idle at least 5 minutes, `ACQUIRED`, hidden `BelowNormal` priority, `-j 8` for builds and tests, and `RELEASED` in `finally`. CTest always excluded `installed_assets` and never ran the viewer. No captures, GPU activity or saved-data writes occurred.
- [PARITY.md](PARITY.md) Release MSVC 19.44.35230.0 (Visual Studio 17 2022) Win32 and x64 CTest suites passed 14/14 on 2026-12-15 (runs 04 and 07) and progressed on 2026-12-16 through 18/18 (runs 14 and 17), 19/19 (runs 20 and 22), 22/22 (runs 24 and 26) and, after repairing run 28's x64 `motion_compare` failure in `3b70b95`, 24/24 on both architectures (runs 29 and 31).
- [Vector helpers](PARITY.md) at `005BB470..005BB48B`, `005BB650..005BB66E` and `005BB840..005BB88D` exclusive (dispatch assignments `005BA02F`, `005BA043`, `005BA057`) matched 68/68 bit-exact cases per helper on both architectures in every passing suite, with 2026-12-15 `PPV1` SHA-256 `AFC06DB5D3AC59624BF600CB2DAE75955A61BC8988F6AF4EAAB7516281A3A5A5`. [Clock checks](DETERMINISM.md) passed 22 fixture checks and 26/26 intact register call sites on both architectures.
- [Model bounds and frame metadata](PARITY.md) committed in `71e17db` (`bounds_synthetic`, `frame_metadata_synthetic`, `bounds_corpus`, `frame_metadata_corpus` via `PREY_MODEL_ROOT`) passed on both architectures from runs 14 and 17 onward, measuring 113 models, 2,639 frames, 240 clips, 733,697 frame vertices, 2,919 keys, zero nonpositive durations and group bytes 284 zero / 6,920 one / 719 other with 15 models varying.
- [World batch trace](RENDER-SPEC.md) run 18 executed read-only Capstone over `004FED31`, `00500CBA`, `004FEC52` and `00500BEC` ranges and observed `004FED4E`/`004FED71` and `00500CDA`/`00500CFD` with no pass/fail count.
- [Static RTTI check](RTTI-CHECK.md) committed in `12b6da8` (`rtti_coverage`, Python 3.9 annotations updated in `fb429df`) passed on Release x64 and Win32 from runs 20 and 22 onward (reusing Release builds 13 and 16 on runs 19 through 22 because only a Python test was added). It confirmed [SYMBOLS.csv](SYMBOLS.csv) matches 362 descriptors across 329 linked tables, 326 immediate parent edges, 30 base-only types and 3 other types with no local table (`005ED3A0` exception, `005F1A48` `std::logic_error`, `005F1A68` `std::out_of_range`), with 9 pointer descriptors excluded. Module independence from the PowerShell exporter is static.
- [Start-height selection](ZON-SPEC.md) committed in `fb429df` (`start_height_synthetic`, `start_height_vectors`, `start_height_compare`) passed on Release x64 and Win32 in runs 24 and 26 (22/22) and re-passed in runs 29 and 31 (24/24). Both architectures reproduced `004050B8` first Y selection after `00405DB4` across 256/256 bit-exact XYZ results and write counts, with identical `PPS1` fixture SHA-256 `F4C7C63B54A81E254DB7B4BA2234AE0FAEC14AC8BF66F22471D8EEABDD749D92`.
- [Motion parity](PHYSICS.md) committed in `3b70b95` (`motion_vectors`, `motion_compare`) passed on Release x64 and Win32 in runs 29 and 31 (24/24 each) after repairing run 28's x64 `UC_ERR_EXCEPTION` via explicit stops before either verified branch successor with original instructions and unchanged C++ code, fixture and expectations. Both architectures produced identical `PPM1` fixtures with SHA-256 `9A1EC7F1EBEB93A488536B54BC8B53C0CA0670DF52E0371BF68DC3DA7EE64466` and matched 216/216 bit-exact post-conversion cases (`pair01=96`, `pair23=48`, `pair45=48`, `pair67=24`) across original decisions `0044E9DE`, `0044EAB4`, `0044EB22` and x87 math `0044EB92` through `0044EBB3` exclusive.

## Not verified

- The original executable, public or private game builds, `PreyNative` viewer and `installed_assets` CTest remain unrun under hold.
- No runtime execution, visual output, gameplay, audio playback, save writes, collision or unmeasured mappings are claimed. Draft code alone is never treated as verified.
- Open technical boundaries include external DLL vtables, stripped types, completeness of custom RNGs, model group-state interpretation, query layer generation at `004E84A0`, grounded and camera height, motion `strtok` and `atof` tokenization, selector helper `00451350`, caller divisions by 100 (`00449E0F`, `00449F76`), live x87 runtime configuration, 53-bit double versus 64-bit extended rounding midpoints outside the synthetic motion matrix, `SClientPhysics` (`005C1694`), sound reference lookups beyond basename matching and D3D7-to-D3D11 world batch equivalence.
- M0 is not assumed complete.

## Assumptions

- The 2026-12-15 launch restriction was lifted for `pp-native` 2026-12-16 gated headless builds, CTest and Unicorn emulation only. All game, viewer and `installed_assets` launches remain under hold.
- No accessible plan Page was found by title in Pages, so the lane brief governs.
- Local `main` `f9cdcef` was already integrated and no remote or `9133816` comparison exists here.
- Private logs live at `H:\PP-scratch\native\verify-1215` and delegation logs live at `H:\PP-scratch\native\agy-runs`. All game data copies stay private outside git.
- Antigravity workers never run tests, and delegation runs are authoring jobs rather than numbered verification runs.

## Commits made and files written

| Commit | Files written |
| --- | --- |
| `71e17db` | `Native/assets.cpp`, `Native/assets.hpp`, `Native/CMakeLists.txt`, `Native/README.md`, `Native/core/bounds.cpp`, `Native/core/bounds.hpp`, `Native/tests/bounds_tests.cpp`, `Native/tests/frame_metadata_tests.cpp`, `Docs/native/DETERMINISM.md` (integrates the 7 recovered 2026-12-15 files) |
| `12b6da8` | `Tools/native/check_rtti.py`, `Native/CMakeLists.txt`, `Docs/native/{RTTI-CHECK,AUDIO,CATALOG,PARITY,PHYSICS,SAVES,SSS-SPEC}.md` |
| `fb429df` | `Native/core/zone.{hpp,cpp}`, `Native/CMakeLists.txt`, `Native/tests/start_height_tests.cpp`, `Tools/native/check_{rtti,start_height}.py`, `Docs/native/ZON-SPEC.md` |
| `3b70b95` | `Native/CMakeLists.txt`, `Native/tests/motion_vectors.cpp`, `Tools/native/check_motion.py`, `Docs/native/PHYSICS.md` |
| Documentation checkpoint | `Docs/native/{STATUS,PARITY,RTTI-CHECK,PHYSICS,ZON-SPEC,RENDER-SPEC}.md`, `Native/README.md` |

## Usage and captures

- Weekly Codex usage was **90% at resumption (08:49:36 CT)** and **90% at the latest 30-minute check (09:19:51 CT)**, with this checkpoint recorded at 09:39 CT.
- Captures none. No GPU activity, no viewer or game launches and no saved-data writes occurred.

## Next steps

1. Next M1 sound references in [AUDIO.md](AUDIO.md), tracing how the 22 numbered `Sound` entries, `LoopSound` and `FootSound`/`SplashSound` slots resolve against catalogue or code.
2. Next M2 world batch arguments in [RENDER-SPEC.md](RENDER-SPEC.md), isolating synthetic batch inputs, buffer selection and state order.
3. Keep `PreyNative`, `installed_assets` and original game builds unlaunched under hold with no execution beyond gated headless runs.

## Antigravity blockers

- `agy-20261216-085441.jsonl` exited with code 1 on exact blocker `invalid model selection (--model gemini-4-neon-high --effort xhigh) conflicts with --effort=xhigh` and no output was accepted. Retried with high effort in `agy-20261216-085505.jsonl`.
- `agy-20261216-091818.jsonl` stalled after six reads and no edits. Codex stopped only its verified worker after about 16 minutes without progress, guard `RELEASED`, and accepted no output. A narrowed repair succeeded in `agy-20261216-093533.jsonl`.
- Antigravity workers never run tests and these authoring jobs do not count as numbered verification runs.

Delegation logs live under `H:\PP-scratch\native\agy-runs\`.

| Date | Model | Log | Outcome |
| --- | --- | --- | --- |
| 2026-12-15 | `gemini-4-neon-high` | `agy-20261215-175430.jsonl` | Bounds authoring reviewed, tested and integrated in `71e17db`. |
| 2026-12-15 | `gemini-4-neon-high` | `agy-20261215-175804.jsonl` | Metadata log ended mid-job. All 7 recovered files reviewed, tested and integrated in `71e17db`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-085041.jsonl` | Accepted CMake and test docs. Missing `PARITY.md` draft from wrong `.run` filenames, recovered via explicit commands next. |
| 2026-12-16 | `gemini-4-neon-high` (`--effort xhigh`) | `agy-20261216-085441.jsonl` | Exit 1 blocker `invalid model selection (--model gemini-4-neon-high --effort xhigh) conflicts with --effort=xhigh`. No output accepted. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-085505.jsonl` | Retried with high effort. Accepted RTTI checker and docs in `12b6da8` except wrong attribution of 90-degree angle to `zone_corpus`, reassigned to `core_synthetic`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-090615.jsonl` | Accepted start-height code and docs, corrected angle attribution and made `check_rtti.py` compatible with Python 3.9 in `fb429df`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-091203.jsonl` | Accepted motion C++ fixture, tests and authoring. Rejected first oracle runner on run 28 validation (`UC_ERR_EXCEPTION`). |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-091818.jsonl` | Stalled after six reads and no edits. Stopped after about 16 minutes, `RELEASED`, no output accepted. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-093533.jsonl` | Accepted narrowed motion oracle repair (explicit stop before either verified branch successor, unchanged C++ and fixture) in `3b70b95`. |

## Command key and run ledger

Shared command templates matching [PARITY.md](PARITY.md). Private logs live at `H:\PP-scratch\native\verify-1215\{id}-{arch}-{action}.{run,out,err}`.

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

| Key | Expansion |
| --- | --- |
| `cfg15(A)` | `$CMAKE -S $SRC -B $DIR/A -G "Visual Studio 17 2022" -A A -DBUILD_TESTING=ON -DPREY_BUILD_VIEWER=ON -DPython3_EXECUTABLE=$PYF -DPREY_ORACLE_IMAGE=$IMG -DPREY_SSS_ROOT=$CORP/scripts -DPREY_WAVE_ROOT=$CORP/audio -DPREY_CATALOG=$CORP/catalog/Dino.cat -DPREY_ZONE_ROOT=$CORP/zones` |
| `cfg16(A)` | `cfg15(A) -DPREY_MODEL_ROOT=$CORP/models` |
| `bld(A)` | `$CMAKE --build $DIR/A --config Release -j 8 -- /nodeReuse:false` |
| `tst(A)` | `$CTEST --test-dir $DIR/A -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V` |
| `trc(ARGS)` | `$PY -B $DIR/probe.py ARGS` |

| ID | Date | Arch | Action | Command | Exit | Elapsed s | Guard | Evidence |
| --- | --- | --- | --- | --- | --- | ---: | --- | --- |
| 01 | 2026-12-15 | x64 | configure | `cfg15(x64)` | empty | 2.78 | RELEASED | Generated tree, launcher lost exit code, retried as 02 |
| 02 | 2026-12-15 | x64 | configure | `cfg15(x64)` | 0 | 0.45 | RELEASED | Clean repeat configure |
| 03 | 2026-12-15 | x64 | build | `bld(x64)` | 0 | 7.86 | RELEASED | Release VS17 build, `PreyNative` not run |
| 04 | 2026-12-15 | x64 | test | `tst(x64)` | 0 | 1.19 | RELEASED | 14/14 passed, 68/68 x3, 22 clock fixtures, 26/26 sites |
| 05 | 2026-12-15 | Win32 | configure | `cfg15(Win32)` | 0 | 2.13 | RELEASED | Clean configure |
| 06 | 2026-12-15 | Win32 | build | `bld(Win32)` | 0 | 7.96 | RELEASED | Release VS17 build, `PreyNative` not run |
| 07 | 2026-12-15 | Win32 | test | `tst(Win32)` | 0 | 1.31 | RELEASED | 14/14 passed, 68/68 x3, 22 clock fixtures, 26/26 sites |
| 08 | 2026-12-15 | x64 | trace | `trc(47904f:f0 472c81:125)` | 0 | 0.16 | RELEASED | Capstone check, position caller, no count |
| 09 | 2026-12-15 | x64 | trace | `trc(405cd6:160 426f72:18a 451350:70 44eb92:48)` | 0 | 0.16 | RELEASED | Capstone check, selection calls, no count |
| 10 | 2026-12-15 | x64 | trace | `trc(419f80:28 44e875:33e 4050b8:3a0 403c99:2d2 405458:220)` | 0 | 0.16 | RELEASED | Capstone check, height branches and motion, no count |
| 11 | 2026-12-15 | x64 | trace | `trc(403140:88 403f6b:24 405165:3f 4e84a0:d0 59ad0e:6 472fdb:1e)` | 0 | 0.16 | RELEASED | Capstone check, getters and slot, no count |
| 12 | 2026-12-16 | x64 | configure | `cfg16(x64)` | 0 | 0.99 | RELEASED | Added `PREY_MODEL_ROOT` |
| 13 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 6.98 | RELEASED | Release build with `71e17db` model tests, `PreyNative` not run |
| 14 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.55 | RELEASED | 18/18 passed, 4 model checks, 68/68 x3, 26/26 clocks |
| 15 | 2026-12-16 | Win32 | configure | `cfg16(Win32)` | 0 | 0.44 | RELEASED | Added `PREY_MODEL_ROOT` |
| 16 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 7 | RELEASED | Release build with `71e17db` model tests, `PreyNative` not run |
| 17 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.78 | RELEASED | 18/18 passed, 4 model checks, 68/68 x3, 26/26 clocks |
| 18 | 2026-12-16 | x64 | trace | `trc(4fed31:52 500cba:51 4fec52:df 500bec:ee)` | 0 | 0.15 | RELEASED | Capstone check, observed 004FED4E/004FED71 and 00500CDA/00500CFD, no count |
| 19 | 2026-12-16 | x64 | configure | `cfg16(x64)` | 0 | 0.48 | RELEASED | Added `rtti_coverage` (`12b6da8`), reused build 13 |
| 20 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.57 | RELEASED | 19/19 passed, RTTI 362/329/326, 68/68 x3, 26/26 clocks |
| 21 | 2026-12-16 | Win32 | configure | `cfg16(Win32)` | 0 | 0.56 | RELEASED | Added `rtti_coverage` (`12b6da8`), reused build 16 |
| 22 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.63 | RELEASED | 19/19 passed, RTTI 362/329/326, 68/68 x3, 26/26 clocks |
| 23 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.59 | RELEASED | Release build with `fb429df` start-height targets |
| 24 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.74 | RELEASED | 22/22 passed, start height 256/256, 68/68 x3, 26/26 clocks, RTTI |
| 25 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.36 | RELEASED | Release build with `fb429df` start-height targets |
| 26 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.06 | RELEASED | 22/22 passed, start height 256/256, 68/68 x3, 26/26 clocks, RTTI |
| 27 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 2.03 | RELEASED | Release build with motion fixture target |
| 28 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 0.60 | RELEASED | 23/24 passed, 1 failed (`motion_compare` `UC_ERR_EXCEPTION`), Win32 not built |
| 29 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.47 | RELEASED | Retry after `3b70b95` Python repair, 24/24 passed, motion 216/216, height 256/256, 68/68 x3, clocks 26/26, RTTI |
| 30 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 2.23 | RELEASED | Release build with `3b70b95` motion fixture target |
| 31 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.49 | RELEASED | 24/24 passed, motion 216/216, height 256/256, 68/68 x3, clocks 26/26, RTTI |

Pre-launch blocks and retries

- On 2026-12-15 run 01 lost its exit code and was retried as run 02. Preflight for the first x64 CTest blocked before launch because the guard script parsed multiple CMake configs, after which the private runner was corrected and run 04 launched safely. A later proposed 2026-12-15 probe was blocked pre-launch by fresh input.
- On 2026-12-16 run 28 failed `motion_compare` with exit 8 and was retried cleanly as run 29 after the Python-only repair in `3b70b95`. Only numbered launches 01 through 31 count.

## Earlier history at a956849

Earlier 2026-12-15 static checkpoints and commit lists (including the preceding `4bdebfc` summary and earlier 2026-12-15 delegation runs) are preserved in git history at commit `a956849`. Key static baselines established there and still current include [Test-NativeLane.ps1](../../Tools/native/Test-NativeLane.ps1) passing all 7 groups on 2026-12-15 (329 vtable pairs, 362 class/struct descriptors, 433 labels, 162 literal references, 259 clock/RNG rows, 123 direct `GetTickCount` IAT `005C0084` sites, 48 D3D7 render-state and 19 texture-stage sites in [D3D7-STATES.csv](D3D7-STATES.csv), 14 SSS scripts with 83 objects and 1,851 fields, 118 WAV entries with 106 ADPCM / 48,012 excess frames and 12 PCM, 83,523-byte catalogue with 1,018 objects, 3 zone maps with 12 sections each and `PlayerStart` zero-Y builder at `00478F11`/`00478F20`, 15 archived save copies and 840 PowerShell motion arithmetic checks).
