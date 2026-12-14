# Controls proposals for Home Lab AI

## Verified

The [input plan](../../Docs/controls/INPUT_PLAN.md), [packaging plan](../../Docs/controls/PACKAGING_PLAN.md) and [staged listing](../../staged/controls/README.md) are separate from Phase 1. The standalone mapper builds without altering the viewer. No shared-file edits or original-game changes were applied.

The [controller monitor](../../Docs/controls/MONITOR.md) now runs independently. [Steam Gamepad](../../staged/controls/steam/README.md) is the proposed controller-only route. Its gamepad output requires a consumer in the target process.

The [Mac session prototype](../../Docs/controls/CONTROLLER_SESSION.md) routes the staged controls to action IDs. The Mac virtual fixture exercised SDL polling, Select release, Start priority, radial input and interruption on removal. [Mac status](controls-status-mac.md) records the build matrix.

The [route test and local inventory reader](../../Docs/controls/CONTROLLER_SESSION.md#local-command-review-for-the-lead) cover all 37 staged intents with synthetic data on Mac. The [shortcut recorder](../../Docs/controls/MONITOR.md#private-shortcut-recording) saved raw and session sample data through the Mac SDL virtual device.

The Mac driver exercised the Walk and Crouch menu modes and raw axis capture during recovery. See [Mac verification](controls-status-mac.md).

## Not verified

The controller host has no gameplay simulation or approved controller Play-Test entry. A schema check does not prove that the launcher routes gamepad input or that the legacy joystick path works.

## Assumptions

- **Future project index** — Link both plans under Experimental. Keep Phase 1 and its A/B procedure unchanged.
- **Future Play-Test entry** — Expose the monitor separately from Phase 1. Give it a run ID and record its backend, device selection and disposable output path. With Clint's approval, test the per-game Steam layout on a private monitor shortcut. Keep the visual preset and mission fixed for later game runs. No changes to global shortcuts or the original installation.
- **Host contract** — Choose one [automatic driver](../../Docs/controls/CONTROLLER_SESSION.md#driver-entry-point) for controller discovery and reconnection. Each wraps one integrated controller host. Forward focus loss, minimize and overlay as separate signals. Forward SDL events before polling. Stop simulation when paused and skip any tick with no returned frame. Show the picker whenever selection clears, including on Pause → Change Controller. Use the south button to pick or reconfirm one endpoint and a fresh press for Resume. Use the local inventory reader against the pinned config and return reviewed conclusions for the 21 new IDs before wiring game behavior. Keep raw lines on EVE. No key injection, pointer translation or Guide binding.
- **Profile host** — Use the [headless controls menu](../../Docs/controls/CONTROLLER_PROFILES.md). The integrated host already forwards each poll once. The renderer needs to expose Resume, Controls, draft changes, duplicate assignments, overwritten actions and storage errors. Read the current menu enums for row positions. Include the two curve controls and [Test page](../../Docs/controls/CONTROLLER_PROFILES.md#testing-the-draft-while-paused) with its live `analogTest()` readings. Offer [Hold and Toggle](../../Docs/controls/CONTROLLER_PROFILES.md#walk-and-crouch) independently for Walk and Crouch. Consume the requested state in `gameplay.held` without applying another toggle. Read versions 1–4 and save a new version 4 generation. Provide a private per-player profile root outside Steam and game data. Preserve earlier generations.
- **Monitor evidence** — Follow the [short Windows handoff](../../Docs/controls/EVE_CHECKLIST.md) after approval. Use a fresh [nine-row sheet](../../staged/controls/steam/trials.csv) on each backend. Record eight trials with `--record` and `pick` and finish with [host recovery](../../Docs/controls/MONITOR.md#integrated-host-recovery). Run `check_trials.py` on the XInput sheet and add `--sdl <SDL-sheet>` for the complete comparison. Use `--before-recovery` only for an interim check. Keep the physical controller and private per-game layout fixed. Report the first failure and stop on a keyboard popup or duplicate response. Keep per-game and global layout copies local. No input trace proves keyboard visibility.
- **Future backup guidance** — Keep independently verified source and progress generations separate. Restore only into an empty destination and select it after validation. Retain the previous generation.
- **Decision for the lead** — Review the proposed single executable and folder argument contract before any integration. Never point the listing at the historical executable or viewer. Only the lead applies staged files after Clint approves. No public submission requested.
