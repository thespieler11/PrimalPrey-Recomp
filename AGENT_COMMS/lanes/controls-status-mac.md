# Controls on Mac · 13 December 2026

## Verified

- Started on clean `mac/controls` at `fd0147b`. Read LANES, controls status and proposals, triage, Phase 1, backup and stability documents. No BOARD, PROTOCOL, root AGENTS or controls inbox in this checkout.
- `7862342` added [offline Steam checks](../../staged/controls/steam/README.md). Seven gamepad groups and 37 ordered controller intents passed. Mutation tests reject keyboard, mouse, Guide, extra activators and incorrect routing.
- `207d160` enabled the headless Mac SDL virtual monitor. Tested all 65,536 synthetic button masks and 256 opposing trigger values. The 13-row virtual CSV matched the archived Windows fixture byte for byte.
- `09df229` added the [controller session](../../Docs/controls/CONTROLLER_SESSION.md). Six direct and 15 radial routes supplement the original 16 mapper rows. Select release, Start priority in both orders and together, device selection, interruption, pause, resume and wheel tests passed.
- `3682763` connected polling helpers and passed the SDL virtual fixture through the session, including removal with the handle open. `3f1f9f5` replayed 486 archived samples, including 473 idle samples with zero session actions.
- [Five-trial checker](../../Docs/controls/MONITOR.md#offline-review-of-the-five-live-button-trials) passed with synthetic trials and rejected a substituted virtual trace. All eight Python tests passed. [Mac build matrix](../../Docs/controls/MAC_TESTS.md) with Apple Clang 21 arm64 and warnings as errors passed Release 5/5 default and 6/6 SDL. Debug SDL with AddressSanitizer and UndefinedBehaviorSanitizer passed 6/6.
- Used ignored `Native/input/build/mac` for local tools only. [CMake 3.31.6](https://pypi.org/project/cmake/3.31.6/) from PyPI and [SDL 3.2.28](https://github.com/libsdl-org/SDL/releases/tag/release-3.2.28) from the official macOS DMG. Verified the DMG SHA-256 `4040be448846cae5584613afe84070bde6e49dfdfca94b97be955ac89a0a386a` against GitHub release metadata. SDK license is zlib, retained with the local SDK. No third-party files added to Git.

### Continuation

- `b74b961` added [shortcut recording](../../Docs/controls/MONITOR.md#private-shortcut-recording). Mac SDL Release passed 7/7 including repeated virtual launches to separate run folders. Original virtual stdout still matched the 13 archived rows byte for byte.
- Seven pair tests passed. Ran the new review CLI on five synthetic recordings and synthetic keyboard observations. The CLI accepted the matching set and rejected a reported popup. The separate five-path command still processed the prior synthetic raw files.

## Not verified

No EVE source files, Windows build, live XInput polling, physical pad, Steam routing, keyboard visibility, gameplay or viewer tested here. No layout applied. The 21 added IDs are routing proposals with unverified game semantics. The offline checker cannot inspect global bindings or prove keyboard suppression. The new live recording options and Steam launch remain untested. The Unity binary and a local license file are present. No Unity project or visual target exists in this native worktree, so no Editor or capture ran.

## Assumptions

- Next mission for the lead after bundle integration and when EVE is idle, rerun Windows default and SDL builds and CTest, then the two-file layout check against the reviewed originals. The Mac work is native and does not need Unity.
- After Clint approves, use a private Gamepad monitor shortcut for the five trials. Keep settings per-game, record keyboard visibility separately, and stop on a popup. No Phase 1 change. See [host and evidence contracts](controls-proposals.md).
- The next Mac task with an approved command inventory is to reconcile the 21 IDs and test host dispatch without guessing game behavior. No EVE access from this lane.
