# pp-native | 2026-12-15 | lane/native

## Verified

- [Test-NativeLane.ps1](../../Tools/native/Test-NativeLane.ps1) completed all seven groups at 17:50 CT. All twelve PowerShell files parsed. A separate negative check rejected a non-.bin image path before attempting to open it. The scratch image SHA-256 is 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. Archive entry hashes matched the private Lab manifest. All program VAs below use base 00400000.
- [Static renderer check](RENDER-SPEC.md) matched the DirectDraw7 and Direct3D7 IIDs, 005CA558 and 005CA348, with the installed SDK. ProcessVertices at 004FED4E and 00500CDA requests transform, clipping and lighting. Draws 004FED71 and 00500CFD pass different buffers. [The state map](D3D7-STATES.csv) reproduced 48 render-state and 19 texture-stage sites. 64 selectors are immediate and three depend on EBP.
- [PlayerStart checks](ZON-SPEC.md) found one match per archived map. The stored Y is nonzero. The builder pushes zero at 00478F11 for the middle coordinate of the vector set at 00478F20. The separate angular factor at 005C2920 matches float 180/pi. Three maps, 12 sections each and nine edge checks still pass.
- [Save check](SAVES.md) covered 15 archived copies including all twelve episode files. Three of 37 bindings have a nonempty second action. The episode marker matches the literal at 005F4840. The two trophy labels match 005FC540 and 005FC54C. No in-place save access.
- [WAVE and script check](AUDIO.md) matched 118 WAV and 14 SSS entries. 291 INFO fields include 194 odd-length fields padded within LIST. The 106 ADPCM files have a combined 48,012 frames of excess last-block capacity. The catalogue check still resolves 1,018 objects in 83,523 bytes.
- [Motion check](PHYSICS.md) matched 11 key references, 49 scalar settings and 34 eight-component lists. The branches at 0044E9EB, 0044EABB and 0044EB2F and arithmetic at 0044EB92 through 0044EBAD support a four-pair model. All 840 comparisons of two independent arithmetic formulations passed in PowerShell.
- [Clock check](DETERMINISM.md) matched 11 first calls after named imports, ten straight paths and the fall-through at 00589146. The intervening helper at 0059B008 in the five time/seed sequences jumps through MSVCRT _chkesp at 005C07F8. Both window lists agree. The same run rechecked 329 vtable pairs, 433 labels, 162 literal references and three oracle dispatch/return pairs.
- Source path check resolved 17 C++ and three Python references in CMake. Git diff whitespace and file inventory checks passed. This turn started from 4bdebfc with local main f9cdcef already contained. No merge, remote access or push.

## Not verified

No native compile, CTest, Python or Unicorn execution. No game, viewer, hybrid, GPU work or captures. The static checks do not prove C++ parity, live control flow, all indirect state calls, selector meanings, camera or ground height, full trophy variants, player physics, decoded audio or D3D11 rendering. The 15 later register candidates still require path checks. M0 remains open.

## Assumptions

The 12/15 lane enablement authorizes offline file checks and the explicitly approved headless Neon wrapper. The EVE hard hold on builds, test executables and game launches remains in force. The lane brief governs pending an accessible plan Page. No fetch of 9133816. Commits use the existing command-scoped Codex identity. Program inputs stayed private.

## Commits and files

| Commit | Files written |
| --- | --- |
| 18b0ee6 | Native/core/wave.{hpp,cpp}, Native/tests/wave_tests.cpp, Native/CMakeLists.txt, Native/README.md, Tools/native/Test-NativeCorpus.ps1, Docs/native/AUDIO.md |
| fe5ce59 | Native/core/saves.{hpp,cpp}, Native/tests/save_tests.cpp, Native/CMakeLists.txt, Native/README.md, Tools/native/Test-NativeSaves.ps1, Docs/native/SAVES.md |
| 48d5702 | Tools/native/Export-NativeRenderer.ps1, Docs/native/{D3D7-STATES.csv,RENDER-SPEC.md} |
| e24c172 | Native/core/zone.{hpp,cpp}, Native/tests/{core_tests,zone_tests}.cpp, Native/README.md, Tools/native/{Test-NativeZones,Test-PlayerStart}.ps1, Docs/native/ZON-SPEC.md |
| 00af7ad | Tools/native/{check_clocks.py,test_check_clocks.py,Test-NativeEvidence.ps1}, Native/CMakeLists.txt, Native/README.md, Docs/native/DETERMINISM.md |
| 0cdb047 | Native/core/motion.{hpp,cpp}, Native/tests/motion_tests.cpp, Native/CMakeLists.txt, Native/README.md, Tools/native/Test-NativeMotion.ps1, Docs/native/PHYSICS.md |
| af158fc | Tools/native/Test-NativeLane.ps1, Native/README.md |
| Closing report | Docs/native/STATUS.md |

Weekly Codex usage was **89% at intake, 90% at 17:47:34 CT and 90% at close**. No captures or capture paths. All commits are local to lane/native.

## Antigravity blockers

None this turn. The previous false refusal is resolved. All four wrapper jobs returned SUCCESS. Completed tool steps were limited to reading, editing and writing files. All eleven returned files were reviewed and accepted with integration changes. No whole assignment was discarded. No worker result was accepted as test evidence.

Private prompts live in `H:\PP-scratch\native\` with the .txt names below. JSONL logs are under `H:\PP-scratch\native\agy-runs\`.

| Prompt | Model | Log | Review |
| --- | --- | --- | --- |
| m1-wave-02.txt | gemini-4-neon-high | agy-20261215-171817.jsonl | Reader and tests accepted. Rejected permissive final INFO padding, added an inner-pad regression and independent counts. |
| m1-saves-02.txt | gemini-4-neon-high | agy-20261215-172427.jsonl | Readers and synthetic tests accepted. Added all twelve filename combinations. |
| m0-clock-check-03.txt | gemini-4-neon-xhigh | agy-20261215-172954.jsonl | Static checker and fixtures accepted. Replaced temporary-file fixtures with in-memory paths and added a branch-into-operand check. |
| m1-motion-04.txt | gemini-4-neon-high | agy-20261215-174301.jsonl | Typed reader and tests accepted. Added pair selection and interpolation from separate image checks. |

## Next step and blockers for Home Lab AI

1. **QUEUED-FOR-MAC** Build PreyCore with the viewer disabled. Run core_synthetic, sss_synthetic, wave_synthetic, saves_synthetic and motion_synthetic. With verified private inputs add sss_corpus, motion_corpus, wave_corpus, catalog_corpus and zone_corpus. See [the input guide](../../Native/README.md).
2. **QUEUED-FOR-MAC** With the pinned private .bin and Python dependencies, run clocks_synthetic, clock_sites, oracle_vectors and oracle_compare. Check all 26 sites and 204 original/native vector comparisons. Keep outputs private.
3. **Cleared Windows host required** Build x86 and x64, then run installed_assets under the guard using only verified copies and PREY_VERIFY_HOME. No approval for game or viewer launches is inferred. No Unity work.
4. The next offline trace is the first height write after 00479034, then the inputs to 0044E875 and SClientPhysics at 005C1694. Live render and audio comparisons stay queued until cleared.

## Earlier checkpoint at 4bdebfc

The following evidence and blocker history refer to the preceding turn.

### Verified

- The lane and local main both started at f9cdcef. The repository has no remote and cannot resolve 9133816. No fetch or merge was needed.
- Extracted only the executable entry from the private Lab archive into an external scratch .bin. Its SHA-256 is 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. The tools check the actual bytes they read before parsing. Preferred image base is 00400000.
- [Export-NativeSymbols -Check](../../Tools/native/Export-NativeSymbols.ps1) reproduced both [SYMBOLS.csv](SYMBOLS.csv) and [VTABLES.md](VTABLES.md). Two scans agreed on 362 class and struct descriptors. An independent table-first pass matched all 329 table-to-descriptor pairs. All 17 requested types have local tables. The three slot checks are SD3D6Parser 005C4AE4 +50 and +28C, and CTex2XAARen 005C56A4 +28.
- Compared all 433 name positions and 162 candidate push operands against the image. Examples include the labels at 005FF26D and 005FF2A5 with candidate references 0050A294 and 0050A362. No log text or original code is exported.
- [Test-NativeEvidence](../../Tools/native/Test-NativeEvidence.ps1) additionally reproduced [259 clock and RNG rows](CLOCK-RNG.csv), checked the five time/srand pairs, the separate 004F6CE9 seed site and the tick operands at 0045D4E7 through 0045D565. Two counts agreed on 123 direct GetTickCount patterns for IAT 005C0084. See [the survey](DETERMINISM.md) for the discrepancy with the roadmap, all source addresses and limits.
- At the initial core split, a source comparison against 2845100 matched the relocated Model, Zone, texture and bind function bodies after normalizing whitespace and explicit empty pixel initialization. The later map change adds origin and first-section tracking to Zone.
- [Test-NativeEvidence](../../Tools/native/Test-NativeEvidence.ps1) matched the oracle's three dispatch assignments at 005BA02F, 005BA043 and 005BA057, and return boundaries at 005BB48B, 005BB66E and 005BB88D exclusive. [PARITY.md](PARITY.md) distinguishes the file checks from the 204 pending comparisons per host.
- [Test-NativeCorpus](../../Tools/native/Test-NativeCorpus.ps1) checked 14 SSS and 118 WAV entries in the private Lab archive against the manifest. [SSS-SPEC.md](SSS-SPEC.md) records 83 objects, 1,851 fields and the three source anomalies. The local unknown-key report totals 475 names and 1,692 occurrences. [AUDIO.md](AUDIO.md) records 106 ADPCM files and 12 PCM files, exact chunk boundaries and 44 matching footstep/splash references.
- [Test-NativeCatalog](../../Tools/native/Test-NativeCatalog.ps1) read 83,523 catalogue bytes sequentially, resolving 643 distinct roots, 1,018 objects and 213 dependency references with no trailing bytes. [CATALOG.md](CATALOG.md) lists the measured layouts and opaque regions.
- [Test-NativeZones](../../Tools/native/Test-NativeZones.ps1) followed all 12 sections through the terminal byte in each of three hash-checked maps. Type 5 stores 00531CC7, 00531CF0 and 00531D19 support X,Z,Y file order. The [zone spec](ZON-SPEC.md) gives dispatch VAs, measured length adjustments and the spawn gap checks. All nine tested edge midpoints matched within 1e-7 file units.
- All four static checks passed together after 2663cfd. The PowerShell parser accepted all seven scripts. The 11 CMake source paths exist. The changed-file inventory contains only source, tests, build configuration and documentation.

### Not verified

33 descriptors have no local table match. A string reference alone does not establish a function address. Register call targets, custom generators, live clock behavior, native SSS round trips, opaque catalogue and map fields, 3D audio parameters and spawn offsets remain open. The starts are above the terrain by 3.143102 and 10.357649 file units. No ground snap was inferred. No native build, live run, capture, save access or parity result. Ghidra was absent from PATH and the common install locations checked. The static inventory uses the existing PowerShell host. Python and Capstone checks are pending.

### Assumptions

The 12/15 enablement permits static work. The EVE hard hold still applies to launches and builds. The Page title lookup returned no accessible match, so the current lane brief governs. The mentioned 9133816 base cannot be compared here. Git lacked an author identity, so commits use a command-scoped Codex identity. No shared Git configuration changed.

### Antigravity blockers

One symbol extractor and synthetic test assignment requested through agy-pp.ps1 with gemini-4-neon-xhigh and xhigh effort. The wrapper returned `REFUSED: NOT_GAMING` before worker startup. Its unanchored GAMING match includes NOT_GAMING. No JSONL, no changes returned, none accepted or rejected. The prompt is in private scratch as m0-rtti-01.txt. No workaround or manager edits. Codex continued locally.

### Delivery

- 8331061 added Tools/native/{NativeImage.ps1,Export-NativeSymbols.ps1} and Docs/native/{SYMBOLS.csv,VTABLES.md,STATUS.md}. 2845100 extended the image reader and added Export-NativeClocks.ps1, Test-NativeEvidence.ps1, CLOCK-RNG.csv and DETERMINISM.md.
- 72ee657 updates Native/{assets.hpp,assets.cpp,core/geometry.hpp,core/geometry.cpp,CMakeLists.txt,main.cpp,render.hpp,tests/core_tests.cpp,README.md}. The new targets have not been compiled.
- 22c38d6 added Native/tests/oracle_vectors.cpp, Tools/native/oracle.py and Docs/native/PARITY.md, with CMake and Test-NativeEvidence updates.
- 7010b72 added Native/core/sss.{hpp,cpp}, Native/tests/sss_tests.cpp, Tools/native/Test-NativeCorpus.ps1, Docs/native/{AUDIO.md,SSS-SPEC.md} and extended Native/CMakeLists.txt.
- 1ebb5a7 added Native/core/catalog.{hpp,cpp}, Native/tests/catalog_tests.cpp, Tools/native/Test-NativeCatalog.ps1, Docs/native/CATALOG.md and updated Native/CMakeLists.txt and tests/core_tests.cpp.
- 2663cfd added Native/core/zone.{hpp,cpp}, Native/tests/zone_tests.cpp, Tools/native/Test-NativeZones.ps1 and Docs/native/ZON-SPEC.md. It also updated Native/{CMakeLists.txt,README.md,assets.hpp,assets.cpp,tests/core_tests.cpp}. The closing documentation commit updates this file and [the build and input guide](../../Native/README.md).
- Weekly usage reported 89% at intake, 89% at the 30-minute check and 89% at close. The first sample was dated 15:06:56 CT and the latest 16:34:42 CT. The current live percentage is unknown. No captures.
