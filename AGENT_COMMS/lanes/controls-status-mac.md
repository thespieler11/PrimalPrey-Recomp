# Controls on Mac · 13 December 2026

## Verified

- Started on clean `mac/controls` at `fd0147b`. Read LANES, controls status and proposals, triage, Phase 1, backup and stability documents. No BOARD, PROTOCOL, root AGENTS or controls inbox in this checkout.
- Apple Clang 21 arm64 baseline synthetic tests passed. [Offline layout check](../../staged/controls/steam/README.md) passed for seven sources and 37 rows. All four Python test methods passed including invalid layout and ledger cases. CTest with SDL enabled passed 2/2 at this step.
- Used ignored `Native/input/build/mac` for local tools only. [CMake 3.31.6](https://pypi.org/project/cmake/3.31.6/) from PyPI and [SDL 3.2.28](https://github.com/libsdl-org/SDL/releases/tag/release-3.2.28) from the official macOS DMG. Verified the DMG SHA-256 `4040be448846cae5584613afe84070bde6e49dfdfca94b97be955ac89a0a386a` against GitHub release metadata. SDK license is zlib, retained with the local SDK. No third-party files added to Git.
- [Mac tests](../../Docs/controls/MAC_TESTS.md) passed Release with warnings as errors, 2/2 default and 3/3 SDL. Exercised all button masks and 256 opposing trigger values. The headless SDL virtual run matched the checked-in Windows virtual CSV byte for byte, including both Select/Start orders, simultaneous press and detach.
- [Controller session](../../Docs/controls/CONTROLLER_SESSION.md) added six direct and 15 radial binding routes alongside the 16 mapper rows. Select release, Start priority, device pinning, interruption, pause, resume, removal and wheel tests passed. Updated ledger checks cover every intent. Release CTest passed 3/3 default and 4/4 SDL with warnings as errors.
- Added one-device polling helpers. The SDL fixture passed through the session, including a virtual removal with the handle open. SDL Debug CTest passed 4/4 under AddressSanitizer and UndefinedBehaviorSanitizer. The low-level CSV comparison still passed.
- Archived replay passed 486 rows, including 473 idle samples with zero session actions. Release CTest passed 4/4 default and 5/5 SDL.

## Not verified

No EVE source files, Windows build, physical pad, Steam routing, keyboard visibility, game, or viewer tested here. No layout applied.

## Assumptions

Next on Mac, prepare the isolated live Select/Start trial check and lead handoff. Keep live checks isolated for the lead and Clint. This is independent native code and needs no Unity or visual changes.
