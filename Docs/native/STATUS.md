# pp-native | 2026-12-15 | lane/native

## Verified

- The lane and local main both started at f9cdcef. The repository has no remote and cannot resolve 9133816. No fetch or merge was needed.
- Read only the executable entry from the private Lab archive into an external scratch .bin. Its SHA-256 is 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. The tools check the actual bytes they read before parsing. Preferred image base is 00400000.
- [Export-NativeSymbols -Check](../../Tools/native/Export-NativeSymbols.ps1) reproduced both [SYMBOLS.csv](SYMBOLS.csv) and [VTABLES.md](VTABLES.md). Two scans agreed on 362 class and struct descriptors. An independent table-first pass matched all 329 table-to-descriptor pairs. All 17 requested types have local tables. The three slot checks are SD3D6Parser 005C4AE4 +50 and +28C, and CTex2XAARen 005C56A4 +28.
- Compared all 433 name positions and 162 candidate push operands against the image. Examples include the labels at 005FF26D and 005FF2A5 with candidate references 0050A294 and 0050A362. No log text or original code is exported.

## Not verified

33 descriptors have no local table match. A string reference alone does not establish a function address. No native build, live run, capture, save access or parity result. Ghidra was absent from PATH and the common install locations checked. The static inventory uses the existing PowerShell host. Python and Capstone checks are pending.

## Assumptions

The 12/15 enablement permits static work. The EVE hard hold still applies to launches and builds. The Page title lookup returned no accessible match, so the current lane brief governs. The mentioned 9133816 base cannot be compared here.

## Antigravity blockers

One symbol extractor and synthetic test assignment requested through agy-pp.ps1 with gemini-4-neon-xhigh and xhigh effort. The wrapper returned `REFUSED: NOT_GAMING` before worker startup. Its unanchored GAMING match includes NOT_GAMING. No JSONL, no changes returned, none accepted or rejected. The prompt is in private scratch as m0-rtti-01.txt. No workaround or manager edits. Codex continued locally.

## Delivery

- Commit for this checkpoint is the one introducing this status file. Files written are Tools/native/NativeImage.ps1, Tools/native/Export-NativeSymbols.ps1 and Docs/native/{SYMBOLS.csv,VTABLES.md,STATUS.md}.
- Weekly usage was 89% at intake and 89% at the symbol checkpoint. The readings lagged the local clock. No captures.
- Next step is a static inventory of clock and random sources. QUEUED-FOR-MAC or a cleared build host with private inputs — native builds, CTest and oracle parity. The Windows viewer requires a cleared Windows host.
