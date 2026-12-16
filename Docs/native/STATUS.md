# pp-native | 2026-12-16 | lane/native

Checkpoint at 10:38 CT. All measured data below was supplied by Codex from gated headless runs. All program VAs use preferred image base 00400000 and the hash-pinned private 1.0.0.1 image SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`. No run occurred after 58 at this checkpoint.

## Verified

- Repository started clean on `lane/native` with local `main` `f9cdcef` already integrated, aside from the 7 recovered files integrated in `71e17db`. No remote exists and no fetch of `9133816` occurred.
- Every numbered run (01 through 58) executed under the host guard with `NOT_GAMING`, idle at least 5 minutes, `ACQUIRED`, hidden `BelowNormal` priority, `-j 8` for builds and tests, and `RELEASED` in `finally`. Consumed corpus and scratch image hashes were re-checked. CTest always excluded `installed_assets` and never ran the viewer. No captures, GPU activity, rendering or saved-data writes occurred.
- [PARITY.md](PARITY.md) Release MSVC 19.44.35230.0 (Visual Studio 17 2022) Win32 and x64 CTest suites passed 14/14 on 2026-12-15 (runs 04 and 07) and progressed on 2026-12-16 through 18/18 (runs 14 and 17), 19/19 (runs 20 and 22), 22/22 (runs 24 and 26), 24/24 after repairing run 28 x64 `motion_compare` in `3b70b95` (runs 29 and 31), 26/26 (runs 33 and 35), 27/27 (runs 38 and 40), 29/29 (runs 42 and 44), 31/31 (runs 46 and 48), 33/33 (runs 50 and 52) and, after repairing run 54 x64 `wave_decode_synthetic` in `3995340`, 35/35 with zero failures on both architectures (runs 56 and 58).
- M0 parity evidence across both Release x64 and Win32 core builds and tests covers all three pure vector helpers bit-exact (68/68 each), start-height selection (256/256 bit-exact), post-conversion motion math (216/216 bit-exact), elapsed-tick clamping (144/144 bit-exact), 22 clock fixtures and 26/26 intact register clock sites, and static RTTI coverage of 362 descriptors across 329 linked tables with 33 documented exceptions, while keeping known remaining gaps open and making no external vtable or RNG completeness claims.
- [Vector helpers](PARITY.md) at `005BB470..005BB48B`, `005BB650..005BB66E` and `005BB840..005BB88D` exclusive (dispatch assignments `005BA02F`, `005BA043`, `005BA057`) matched 68/68 bit-exact cases per helper on both architectures in every passing suite, with 2026-12-15 `PPV1` SHA-256 `AFC06DB5D3AC59624BF600CB2DAE75955A61BC8988F6AF4EAAB7516281A3A5A5`. [Clock checks](DETERMINISM.md) passed 22 fixture checks and 26/26 intact register call sites on both architectures.
- [Model bounds and frame metadata](PARITY.md) committed in `71e17db` (`bounds_synthetic`, `frame_metadata_synthetic`, `bounds_corpus`, `frame_metadata_corpus` via `PREY_MODEL_ROOT`) passed on both architectures from runs 14 and 17 onward, measuring 113 models, 2,639 frames, 240 clips, 733,697 frame vertices, 2,919 keys, zero nonpositive durations and group bytes 284 zero / 6,920 one / 719 other with 15 models varying.
- [World batch trace](RENDER-SPEC.md) run 18 executed read-only Capstone over `004FED31`, `00500CBA`, `004FEC52` and `00500BEC` ranges and observed `004FED4E`/`004FED71` and `00500CDA`/`00500CFD` with no pass/fail count.
- [Static RTTI check](RTTI-CHECK.md) committed in `12b6da8` (`rtti_coverage`, Python 3.9 annotations updated in `fb429df`) passed on Release x64 and Win32 from runs 20 and 22 onward (reusing Release builds 13 and 16 on runs 19 through 22 because only a Python test was added). It confirmed [SYMBOLS.csv](SYMBOLS.csv) matches 362 descriptors across 329 linked tables, 326 immediate parent edges, 30 base-only types and 3 other types with no local table (`005ED3A0` exception, `005F1A48` `std::logic_error`, `005F1A68` `std::out_of_range`), with 9 pointer descriptors excluded. Module independence from the PowerShell exporter is static.
- [Start-height selection](ZON-SPEC.md) committed in `fb429df` (`start_height_synthetic`, `start_height_vectors`, `start_height_compare`) passed on Release x64 and Win32 in runs 24 and 26 (22/22) and re-passed in runs 29 and 31 (24/24). Both architectures reproduced `004050B8` first Y selection after `00405DB4` across 256/256 bit-exact XYZ results and write counts, with identical `PPS1` fixture SHA-256 `F4C7C63B54A81E254DB7B4BA2234AE0FAEC14AC8BF66F22471D8EEABDD749D92`.
- [Motion parity](PHYSICS.md) committed in `3b70b95` (`motion_vectors`, `motion_compare`) passed on Release x64 and Win32 in runs 29 and 31 (24/24 each) after repairing run 28's x64 `UC_ERR_EXCEPTION` via explicit stops before either verified branch successor with original instructions and unchanged C++ code, fixture and expectations. Both architectures produced identical `PPM1` fixtures with SHA-256 `9A1EC7F1EBEB93A488536B54BC8B53C0CA0670DF52E0371BF68DC3DA7EE64466` and matched 216/216 bit-exact post-conversion cases (`pair01=96`, `pair23=48`, `pair45=48`, `pair67=24`) across original decisions `0044E9DE`, `0044EAB4`, `0044EB22` and x87 math `0044EB92` through `0044EBB3` exclusive.
- [Sound reference join](AUDIO.md) committed in `38f12a9` (`sound_refs_synthetic`, `sound_refs_corpus`) passed on Release x64 and Win32 in runs 33 and 35 (26/26 each) and re-passed in all later passing suites. Both architectures reported identical counts across 72 fields in 14 scripts and 118 distinct WAV stems, with 28 footstep fields (26 direct, 2 none), 20 splash fields (18 direct, 2 none), 2 loop fields (1 direct, 1 empty) and all 22 numbered `Sound` fields unresolved under direct and exact catalogue lookups (45 direct unique, 4 none, 1 empty, 22 unresolved, zero ambiguous or catalogue-only resolutions). Catalogue joins measured 124 kind 2 records (121 WAV matched items across 117 distinct stems) and 148 kind 20 records (145 dependencies, 132 matched second labels across 106 stems). No runtime inference, missing-file claim or audio playback occurred.
- [World batch argument check](RENDER-SPEC.md) committed in `b06439e` (`world_batch_compare`) followed read-only Capstone trace run 36 (`45d4e7:88`, `533220:3b3`, `5335d3:1fa`, observing tick and type 20/21 loader spans with no pass/fail totals) and passed on Release x64 and Win32 in runs 38 and 40 (27/27 each) and all later passing suites. Each suite verified 5/5 synthetic batches across all 4 setup spans stopping before COM calls, confirming ESI source to EDI destination in `ProcessVertices` frames `004FED4E` and `00500CDA` (op `0405`, flags 0) and `DrawIndexedPrimitiveVB` at `004FED71` (vb EDI) and `00500CFD` (vb ESI) with primitive 4, start 0 and flags 0, leaving vertex buffer as the only differing draw argument. Neither GPU execution nor transforms, index contents or draw results were tested.
- [Elapsed-tick parity](DETERMINISM.md) committed in `4d531a2` (`tick_vectors`, `tick_compare`) passed on Release x64 and Win32 in runs 42 and 44 (29/29 each) and all later passing suites. Both architectures matched `0045D518..0045D53F` and `0045D54F..0045D559` exclusive across 144/144 bit-exact cases (84 pass-through with 12 wrapped and 72 unwrapped, 60 clamped with 30 wrapped and 30 unwrapped, 42 wrapped and 102 unwrapped total) including the 1000 and 1001 boundaries, with identical `PPT1` SHA-256 `FA58F2D63F69EF6B0B99D99BD7F5CA507B3B04BF6AB1A279FF3A5EF51B5C5F82`. No live initialization or time acquisition was tested.
- [Zone sections 20 and 21](ZON-SPEC.md) committed in `43f331d` (`zone_extra_synthetic`, `zone_extra_corpus`) passed on Release x64 and Win32 in runs 46 and 48 (31/31 each) and all later passing suites. Synthetic tests checked 4 valid layouts and 21 rejections, and corpus checks verified exact consumption across all three maps with section 20 measuring 573 bytes (8 records, 8 strings, 252 text bytes) in each map and section 21 measuring 98 bytes (2 records, 61 text bytes) in `cretaceous13.zon` and a 1-byte zero count in the other two maps. Scalar semantics and field types remain open.
- [Zone section 23 corners](ZON-SPEC.md) committed in `41d85f5` (`zone_corners_synthetic`, `zone_corners_corpus`) passed on Release x64 and Win32 in runs 50 and 52 (33/33 each) and all later passing suites. An independent raw offset walk verified 657,309 layer corners per suite, with each hunt measuring 43,806 faces, 0 zero-layer faces, 105,657 layers, 316,971 corners, 185,553 alpha below 255, 129,274 mid alpha, 316,389 UVs outside 0..1, 314,825 negative UVs, 2 color seam vertices and 14,778 attribute seam vertices, and the gallery measuring 7,789 faces, 0 zero-layer faces, 7,789 layers, 23,367 corners, 0 alpha below 255, 0 mid alpha, 10,601 UVs outside 0..1, 8,617 negative UVs, 195 color seam vertices and 3,298 attribute seam vertices. No RGB channel order, blend state, geometry visibility or renderer parity is claimed.
- [In-memory WAV decoder](AUDIO.md) integrated in `3995340` (`wave_decode_synthetic`, `wave_decode_corpus`) passed on Release x64 and Win32 in runs 56 and 58 (35/35 each, zero failures) after run 54 failed x64 `wave_decode_synthetic` on truncated RIFF alignment padding and was repaired in production code only with `Native/tests/wave_decode_tests.cpp` SHA-256 unchanged at `05D3B189754B6E539F4B3EC44623376AB84BD77B709BD9D6C738C4DE65F34C93`. Both architectures measured 118 files (106 ADPCM with 8,388,020 frames and 48,012 trimmed, 12 PCM with 307,413 frames at 22,050 Hz and 4,989,855 frames at 44,100 Hz, 5,305,604 blocks) with block versus full agreement only and no independent original audio comparison or listening.

## Not verified

- The original executable, public or private game builds, `PreyNative` viewer and `installed_assets` CTest remain unrun under hold.
- No runtime execution, visual output, gameplay, audio playback, independent original audio output comparison, save writes, collision or unmeasured mappings are claimed. Draft code alone is never treated as verified.
- Open technical boundaries include external DLL vtables, stripped types, completeness of custom RNGs, model group-state interpretation, query layer generation at `004E84A0`, grounded and camera height, motion `strtok` and `atof` tokenization, selector helper `00451350`, caller divisions by 100 (`00449E0F`, `00449F76`), live x87 runtime configuration, 53-bit double versus 64-bit extended rounding midpoints outside the synthetic motion matrix, `SClientPhysics` (`005C1694`), live time acquisition and first-update tick initialization (`0045D503` through `0045D516`), runtime resolution of the 22 numbered `Sound` entries and `none` slots, zone section 20 and 21 scalar semantics and types, section 23 RGB channel order, blend state and visibility, and D3D7-to-D3D11 GPU transforms, index contents, draw results and visual equivalence.
- M0 acceptance is bounded strictly to the measured core parity, static RTTI with 33 documented exceptions and dual-architecture Release builds above, with no claim of completeness beyond measured evidence.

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
| `733e579` | `Docs/native/{STATUS,PARITY,RTTI-CHECK,PHYSICS,ZON-SPEC,RENDER-SPEC}.md`, `Native/README.md` |
| `38f12a9` | `Docs/native/AUDIO.md`, `Native/CMakeLists.txt`, `Native/core/sound_refs.{cpp,hpp}`, `Native/tests/sound_refs_tests.cpp` |
| `b06439e` | `Native/CMakeLists.txt`, `Docs/native/RENDER-SPEC.md`, `Tools/native/check_world_batch.py` |
| `4d531a2` | `Native/CMakeLists.txt`, `Native/tests/tick_vectors.cpp`, `Tools/native/check_ticks.py`, `Docs/native/DETERMINISM.md` |
| `43f331d` | `Native/CMakeLists.txt`, `Docs/native/ZON-SPEC.md`, `Native/core/zone.{cpp,hpp}`, `Native/tests/zone_extra_tests.cpp` |
| `41d85f5` | `Native/CMakeLists.txt`, `Docs/native/ZON-SPEC.md`, `Native/core/zone.{cpp,hpp}`, `Native/tests/zone_corner_tests.cpp` |
| `3995340` | `Native/CMakeLists.txt`, `Docs/native/AUDIO.md`, `Native/core/wave_decode.{hpp,cpp}`, `Native/tests/wave_decode_tests.cpp` (integrates `102643` and `103422`) |
| Documentation checkpoint | `Docs/native/{STATUS,PARITY,AUDIO,DETERMINISM,RENDER-SPEC,ZON-SPEC}.md`, `Native/README.md` |

## Usage and captures

- Weekly Codex usage was **90% at intake (08:49:36 CT)**, **90% at 09:19:51 CT**, **90% at 09:49:45 CT** and **90% at the latest check (10:19:43 CT)**, with this documentation checkpoint recorded at 10:38 CT and no run after 58.
- Captures none. No GPU activity, no viewer or game launches and no saved-data writes occurred.

## Next steps

1. Next M2 scene batches from decoded zone UVs and model geometry in `PreyCore`.
2. Next compile-only x64 D3D11 static library with no live device or rendering launch.
3. Keep `PreyNative`, `installed_assets` and original game builds unlaunched under hold with no execution beyond gated headless runs.

## Antigravity blockers

- `agy-20261216-085441.jsonl` exited with code 1 on exact blocker `invalid model selection (--model gemini-4-neon-high --effort xhigh) conflicts with --effort=xhigh` and no output was accepted. Retried with high effort in `agy-20261216-085505.jsonl`.
- `agy-20261216-091818.jsonl` stalled after six reads and no edits. Codex stopped only its verified worker after about 16 minutes without progress, guard `RELEASED`, and accepted no output. A narrowed repair succeeded in `agy-20261216-093533.jsonl`.
- `agy-20261216-100052.jsonl` had its tick fixture and CMake changes accepted, while its instruction-by-instruction validation table was rejected before build under the private material restriction and replaced by `agy-20261216-100747.jsonl` with no instruction table committed.
- `agy-20261216-102643.jsonl` initial WAV decoder production code was rejected on validation run 54 (`wave_decode_synthetic` failed `"accepted truncated storage in full decode"`) and repaired in production code only by `agy-20261216-103422.jsonl` with unchanged test file SHA-256 `05D3B189754B6E539F4B3EC44623376AB84BD77B709BD9D6C738C4DE65F34C93`.
- Antigravity workers never run tests and these authoring jobs do not count as numbered verification runs. All new 2026-12-16 jobs from `094000` onward ran `gemini-4-neon-high` at high effort with manager.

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
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-094000.jsonl` | Accepted documentation checkpoint commit `733e579`, verified prior 01..31 command keys. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-094347.jsonl` | Accepted sound reference index, tests and docs in `38f12a9`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-095454.jsonl` | Accepted M2 offline world batch argument checker and docs in `b06439e`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-100052.jsonl` | Accepted tick fixture and CMake wiring. Rejected instruction-by-instruction validation table before build under private material restriction. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-100747.jsonl` | Accepted focused structural tick checker and docs replacing the rejected draft in `4d531a2` with no instruction table committed. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-101244.jsonl` | Accepted zone section 20 and 21 decoder, tests and docs in `43f331d`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-101955.jsonl` | Accepted terrain section 23 corner reader, tests and docs in `41d85f5`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-102643.jsonl` | WAV decoder draft. Initial production code rejected on run 54 (`wave_decode_synthetic` accepted truncated RIFF alignment byte), tests kept unchanged. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-103422.jsonl` | Accepted production-only WAV decoder repair checking whole RIFF span and padding with unchanged test SHA-256, integrated with `102643` in `3995340`. |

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
| 32 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.49 | RELEASED | Release build with `38f12a9` sound reference targets, `PreyNative` not run |
| 33 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.59 | RELEASED | 26/26 passed, 0 failed, `sound_refs_synthetic` and `sound_refs_corpus` (72 fields, 118 stems, 45 direct, 4 none, 1 empty, 22 unresolved), prior checks unchanged |
| 34 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.41 | RELEASED | Release build with `38f12a9` sound reference targets, `PreyNative` not run |
| 35 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.96 | RELEASED | 26/26 passed, 0 failed, `sound_refs_synthetic` and `sound_refs_corpus` identical counts, prior checks unchanged |
| 36 | 2026-12-16 | x64 | trace | `trc(45d4e7:88 533220:3b3 5335d3:1fa)` | 0 | 0.15 | RELEASED | Read-only Capstone trace, tick and type 20/21 loader spans observed, no pass/fail totals |
| 37 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 1.48 | RELEASED | Release build with `b06439e` world batch check, `PreyNative` not run |
| 38 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.64 | RELEASED | 27/27 passed, 0 failed, `world_batch_compare` 5/5 batches x 4 setup spans before COM, prior checks unchanged |
| 39 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 1.74 | RELEASED | Release build with `b06439e` world batch check, `PreyNative` not run |
| 40 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.51 | RELEASED | 27/27 passed, 0 failed, `world_batch_compare` 5/5 batches x 4 setup spans before COM, prior checks unchanged |
| 41 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 2.2 | RELEASED | Release build with `4d531a2` tick fixture target, `PreyNative` not run |
| 42 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 1.41 | RELEASED | 29/29 passed, 0 failed, `tick_vectors` and `tick_compare` 144/144 bit-exact (84 pass-through, 60 clamped), prior checks unchanged |
| 43 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 1.92 | RELEASED | Release build with `4d531a2` tick fixture target, `PreyNative` not run |
| 44 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.61 | RELEASED | 29/29 passed, 0 failed, `tick_vectors` and `tick_compare` 144/144 bit-exact (84 pass-through, 60 clamped), prior checks unchanged |
| 45 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.03 | RELEASED | Release build with `43f331d` zone section 20/21 targets, `PreyNative` not run |
| 46 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.8 | RELEASED | 31/31 passed, 0 failed, `zone_extra_synthetic` (4 valid, 21 rejected) and `zone_extra_corpus`, prior checks unchanged |
| 47 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.01 | RELEASED | Release build with `43f331d` zone section 20/21 targets, `PreyNative` not run |
| 48 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.02 | RELEASED | 31/31 passed, 0 failed, `zone_extra_synthetic` (4 valid, 21 rejected) and `zone_extra_corpus`, prior checks unchanged |
| 49 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 6.54 | RELEASED | Release build with `41d85f5` zone corner targets, `PreyNative` not run |
| 50 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 1.91 | RELEASED | 33/33 passed, 0 failed, `zone_corners_synthetic` and `zone_corners_corpus` (657,309 corners), prior checks unchanged |
| 51 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.44 | RELEASED | Release build with `41d85f5` zone corner targets, `PreyNative` not run |
| 52 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.19 | RELEASED | 33/33 passed, 0 failed, `zone_corners_synthetic` and `zone_corners_corpus` (657,309 corners), prior checks unchanged |
| 53 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.71 | RELEASED | Release build with initial `102643` WAV decoder targets, `PreyNative` not run |
| 54 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 2.01 | RELEASED | 34/35 passed, 1 failed (`wave_decode_synthetic` accepted truncated storage in full decode), `wave_decode_corpus` and prior checks passed, Win32 not built |
| 55 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.12 | RELEASED | Release build with `3995340` production-only WAV decoder repair, `PreyNative` not run |
| 56 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.9 | RELEASED | 35/35 passed, 0 failed, `wave_decode_synthetic` and `wave_decode_corpus` (118 files, 5,305,604 blocks), prior checks unchanged |
| 57 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.82 | RELEASED | Release build with `3995340` WAV decoder targets, `PreyNative` not run |
| 58 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.55 | RELEASED | 35/35 passed, 0 failed, `wave_decode_synthetic` and `wave_decode_corpus` (118 files, 5,305,604 blocks), prior checks unchanged |

Pre-launch blocks and retries

- On 2026-12-15 run 01 lost its exit code and was retried as run 02. Preflight for the first x64 CTest blocked before launch because the guard script parsed multiple CMake configs, after which the private runner was corrected and run 04 launched safely. A later proposed 2026-12-15 probe was blocked pre-launch by fresh input.
- On 2026-12-16 run 28 failed `motion_compare` with exit 8 and was retried cleanly as run 29 after the Python-only repair in `3b70b95`.
- On 2026-12-16 run 54 failed `wave_decode_synthetic` with exit 8 (`34/35` passed, `1` failed) because the initial `102643` decoder checked only the data span when a trailing RIFF alignment byte was truncated. Win32 was not built until production-only repair `103422` (`3995340`, unchanged test file SHA-256), after which runs 55 through 58 passed `35/35` on both architectures. Only numbered launches 01 through 58 count.

## Earlier history at a956849

Earlier 2026-12-15 static checkpoints and commit lists (including the preceding `4bdebfc` summary and earlier 2026-12-15 delegation runs) are preserved in git history at commit `a956849`. Key static baselines established there and still current include [Test-NativeLane.ps1](../../Tools/native/Test-NativeLane.ps1) passing all 7 groups on 2026-12-15 (329 vtable pairs, 362 class/struct descriptors, 433 labels, 162 literal references, 259 clock/RNG rows, 123 direct `GetTickCount` IAT `005C0084` sites, 48 D3D7 render-state and 19 texture-stage sites in [D3D7-STATES.csv](D3D7-STATES.csv), 14 SSS scripts with 83 objects and 1,851 fields, 118 WAV entries with 106 ADPCM / 48,012 excess frames and 12 PCM, 83,523-byte catalogue with 1,018 objects, 3 zone maps with 12 sections each and `PlayerStart` zero-Y builder at `00478F11`/`00478F20`, 15 archived save copies and 840 PowerShell motion arithmetic checks).
