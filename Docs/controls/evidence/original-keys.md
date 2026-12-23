# Original desktop and controller input diagnostic

## Verified

The [compiled route comparison](../../../Native/input/route_tests.cpp) matched all 37 rows of the [input ledger](../../../staged/controls/steam/bindings.csv) through the direct desktop session, in-memory SDL desktop events, synthetic XInput and a virtual SDL pad. Each desktop press produced one matching action and hold. For movement and look, the digital action also agreed with the axis direction.

The optional [SDL desktop adapter](../../../Native/input/sdl_desktop.hpp) now reads eleven more letter positions and the ten top-row digits. The [mapper](../../../Native/input/input.cpp) keeps digital gamepad positions separate from desktop positions and obtains triggers from their analog channels. Existing controller and action bit positions stayed unchanged. Rebuild all native consumers together because the shared control set has grown from 32 to 53 entries.

The [synthetic tests](../../../Native/input/tests.cpp) covered all 21 added positions held on entry and tapped between updates. They also checked shared remaps, Esc priority, stale repeats, events for another window and stray bits in the wrong input source. No window opened and no input event was posted.

Windows x64 Release passed all 25 default CTest cases and 27 SDL cases. The remaining two SDL suites ran separately with gaming checks before each child launch. Both timing tests and seven virtual recording tests passed. Archived and rebuilt offline reviews each matched 18 trials and 1,552 sample pairs. All 18 completed CSV hashes matched. Select alone produced Mission on release. All three Select+Start orders produced one Pause on each backend.

### Local captures

These diagnostic paths are relative to the ignored `Native/input/build/` folder.

| Run | Path |
| --- | --- |
| Default | `eve-default/original-keys-8a12785e7d144a65ada997b8037c62fe.txt` |
| SDL | `eve-sdl/original-keys-883a92998a894c5abeecd715b52cdeff.txt` |
| Timing | `eve-sdl/original-keys-timing-58a70f8f7c59464180cfe27a5f92e17a.txt` |
| Virtual recordings | `eve-sdl/original-keys-recording-95e4a7053fcd49209eee84e8297143a3.txt` |
| Archive | `eve-sdl/replay-85933888e67b4b659b637b8c177d4355.md` |
| Rebuilt | `eve-sdl/timed recordings e96v30p3/diagnostic.md` |

## Not verified

Gameplay effects and the original command timing for the 21 additional actions remain unverified. The diagnostic compares output IDs. It cannot establish physical keyboard layout, controller identity, active Steam routing or keyboard visibility. No live device or visual capture was used.

## Assumptions

Desktop gameplay is a separate opt-in path. Keep Clint on the controller host with gamepad output. Use physical scancodes for the letter and top-row digit positions. The host can consume a desktop press edge or held state. Controller wheel choices keep their existing release-only behavior.
