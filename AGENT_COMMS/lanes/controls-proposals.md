# Controls proposals for Home Lab AI

## Verified

The [input plan](../../Docs/controls/INPUT_PLAN.md), [packaging plan](../../Docs/controls/PACKAGING_PLAN.md) and [staged listing](../../staged/controls/README.md) are separate from Phase 1. The standalone mapper builds without altering the viewer. No shared-file edits or original-game changes were applied.

## Not verified

There is no native gameplay host or approved controller Play-Test entry. A schema check does not prove that the launcher routes gamepad input or that the legacy joystick path works.

## Assumptions

- **Future project index** — Link both plans under Experimental. Keep Phase 1 and its A/B procedure unchanged.
- **Future Play-Test entry** — After Clint approves a separate native test build, give it its own run ID, input profile, backend and disposable state. Expose a controller monitor first with live axes, trigger meters, device count, action edges and a visible neutral prompt. Do not record raw keystrokes. Keep the visual preset and mission fixed. Use the cards in the two plans.
- **Future backup guidance** — Keep independently verified source and progress generations separate. Restore only into an empty destination and select it after validation. Retain the previous generation.
- **Decision for the lead** — Review the proposed single executable and folder argument contract before any integration. Never point the listing at the historical executable or viewer. Only the lead applies staged files after Clint approves. No public submission requested.
