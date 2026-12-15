# pp-native | 2026-12-15 | lane/native

## Verified

- The lane and local main both started at f9cdcef. The repository has no remote and cannot resolve 9133816. No fetch or merge was needed.
- Read only the executable entry from the private Lab archive into an external scratch .bin. Its SHA-256 is 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. The tools check the actual bytes they read before parsing. Preferred image base is 00400000.
- [Export-NativeSymbols -Check](../../Tools/native/Export-NativeSymbols.ps1) reproduced both [SYMBOLS.csv](SYMBOLS.csv) and [VTABLES.md](VTABLES.md). Two scans agreed on 362 class and struct descriptors. An independent table-first pass matched all 329 table-to-descriptor pairs. All 17 requested types have local tables. The three slot checks are SD3D6Parser 005C4AE4 +50 and +28C, and CTex2XAARen 005C56A4 +28.
- Compared all 433 name positions and 162 candidate push operands against the image. Examples include the labels at 005FF26D and 005FF2A5 with candidate references 0050A294 and 0050A362. No log text or original code is exported.
- [Test-NativeEvidence](../../Tools/native/Test-NativeEvidence.ps1) additionally reproduced [259 clock and RNG rows](CLOCK-RNG.csv), checked the five time/srand pairs, the separate 004F6CE9 seed site and the tick operands at 0045D4E7 through 0045D565. Two counts agreed on 123 direct GetTickCount patterns for IAT 005C0084. See [the survey](DETERMINISM.md) for the discrepancy with the roadmap, all source addresses and limits.
- A source comparison against 2845100 matched the relocated Model, Zone, texture and bind function bodies after normalizing whitespace and explicit empty pixel initialization. A separate check found no windows.h, user32 or gdi32 dependency in the core sources.
- [Test-NativeEvidence](../../Tools/native/Test-NativeEvidence.ps1) matched the oracle's three dispatch assignments at 005BA02F, 005BA043 and 005BA057, and return boundaries at 005BB48B, 005BB66E and 005BB88D exclusive. [PARITY.md](PARITY.md) distinguishes the file checks from the 204 pending comparisons per host.
- [Test-NativeCorpus](../../Tools/native/Test-NativeCorpus.ps1) checked 14 SSS and 118 WAV entries in the private Lab archive against the manifest. [SSS-SPEC.md](SSS-SPEC.md) records 83 objects, 1,851 fields and the three source anomalies. The local unknown-key report totals 475 names and 1,692 occurrences. [AUDIO.md](AUDIO.md) records 106 ADPCM files and 12 PCM files, exact chunk boundaries and 44 matching footstep/splash references.
- [Test-NativeCatalog](../../Tools/native/Test-NativeCatalog.ps1) read 83,523 catalogue bytes sequentially, resolving 643 distinct roots, 1,018 objects and 213 dependency references with no trailing bytes. [CATALOG.md](CATALOG.md) lists the measured layouts and opaque regions.
- [Test-NativeZones](../../Tools/native/Test-NativeZones.ps1) followed all 12 sections through the terminal byte in each of three hash-checked maps. Type 5 stores 00531CC7, 00531CF0 and 00531D19 support X,Z,Y file order. The [zone spec](ZON-SPEC.md) gives dispatch VAs, measured length adjustments and the spawn gap checks. All nine tested edge midpoints matched within 1e-7 file units.

## Not verified

33 descriptors have no local table match. A string reference alone does not establish a function address. Register call targets, custom generators, live clock behavior, native SSS round trips, opaque catalogue and map fields, 3D audio parameters and spawn offsets remain open. The starts are above the terrain by 3.143102 and 10.357649 file units. No ground snap was inferred. No native build, live run, capture, save access or parity result. Ghidra was absent from PATH and the common install locations checked. The static inventory uses the existing PowerShell host. Python and Capstone checks are pending.

## Assumptions

The 12/15 enablement permits static work. The EVE hard hold still applies to launches and builds. The Page title lookup returned no accessible match, so the current lane brief governs. The mentioned 9133816 base cannot be compared here.

## Antigravity blockers

One symbol extractor and synthetic test assignment requested through agy-pp.ps1 with gemini-4-neon-xhigh and xhigh effort. The wrapper returned `REFUSED: NOT_GAMING` before worker startup. Its unanchored GAMING match includes NOT_GAMING. No JSONL, no changes returned, none accepted or rejected. The prompt is in private scratch as m0-rtti-01.txt. No workaround or manager edits. Codex continued locally.

## Delivery

- 8331061 added Tools/native/{NativeImage.ps1,Export-NativeSymbols.ps1} and Docs/native/{SYMBOLS.csv,VTABLES.md,STATUS.md}. 2845100 extended the image reader and added Export-NativeClocks.ps1, Test-NativeEvidence.ps1, CLOCK-RNG.csv and DETERMINISM.md.
- 72ee657 updates Native/{assets.hpp,assets.cpp,core/geometry.hpp,core/geometry.cpp,CMakeLists.txt,main.cpp,render.hpp,tests/core_tests.cpp,README.md}. The new targets have not been compiled.
- 22c38d6 added Native/tests/oracle_vectors.cpp, Tools/native/oracle.py and Docs/native/PARITY.md, with CMake and Test-NativeEvidence updates.
- 7010b72 added Native/core/sss.{hpp,cpp}, Native/tests/sss_tests.cpp, Tools/native/Test-NativeCorpus.ps1, Docs/native/{AUDIO.md,SSS-SPEC.md} and extended Native/CMakeLists.txt.
- 1ebb5a7 added Native/core/catalog.{hpp,cpp}, Native/tests/catalog_tests.cpp, Tools/native/Test-NativeCatalog.ps1, Docs/native/CATALOG.md and updated Native/CMakeLists.txt and tests/core_tests.cpp.
- The zone checkpoint adds Native/core/zone.{hpp,cpp}, Native/tests/zone_tests.cpp, Tools/native/Test-NativeZones.ps1 and Docs/native/ZON-SPEC.md. It also updates Native/{CMakeLists.txt,README.md,assets.hpp,assets.cpp,tests/core_tests.cpp}.
- Weekly usage was 89% at intake and 89% at the 30-minute check. The last available sample still says 16:34:42 CT. No captures.
- QUEUED-FOR-MAC — build PreyCore and run core_synthetic, sss_synthetic, sss_corpus, catalog_corpus, zone_corpus and oracle_compare with approved private inputs. Windows x86 and x64 builds and installed_assets need a cleared Windows host.
