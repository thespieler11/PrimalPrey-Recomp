# Controller prompt diagnostic

## Verified

The [lookup](../../../Native/input/controller_prompts.hpp) resolves a native action to its physical gamepad controls. The [route test](../../../Native/input/route_tests.cpp) took the action from each desktop input in the 37-row ledger, followed the proposed controller gesture, and compared the resulting native output with the ledger.

Each backend passed 74 cases. The first 37 used default settings. The other 37 swapped sticks, inverted vertical look, changed Walk and Crouch to toggles, and rotated the direct and radial assignments within their respective groups. Both synthetic XInput and virtual SDL selected the expected sectors, waited for release on wheel actions and Mission, and matched the expected movement and look directions.

The [profile tests](../../../Native/input/profile_tests.cpp) checked prompts against 372 legal individual binding choices, including unbinding. They also exercised eleven shared direct sources, fifteen shared wheel positions, zero camera speeds and fixed menu exclusions. The [host test](../../../Native/input/host_tests.cpp) kept the active South assignment while the draft offered East. Select+Start with Confirm held left the swap pending.

The archived offline review passed all 18 trials and matched 1,552 paired samples. Select alone produced Mission on release. All three Select+Start orders produced one Pause per backend. The staged layout kept separate Start and Select assignments and seven controller sources. The Windows Release builds passed 12 targeted default checks and 14 targeted SDL checks.

### Local captures

These diagnostic paths are relative to the ignored `Native/input/build/` directory.

- `eve-default/controller-prompts-b25b44f395ed4a9fba0a6717f0a6bac0.txt`
- `eve-sdl/controller-prompts-70fc517aee594bafa5213e0f25485c17.txt`
- `eve-sdl/replay-46d9c231a9724e01a399ddc8fe6cd5ea.md`

## Not verified

Rendered glyphs, live Steam routing, keyboard visibility, physical controller identity and gameplay effects remain unobserved. The 18-trial review used archived recordings. No visual capture was taken.

## Assumptions

The caller supplies a validated applied profile, draft or preview. Physical control positions stay independent of glyph artwork and localization. Wheel direction follows the physical look stick even when pitch is inverted. Zero yaw or pitch speed disables that axis's gameplay hint.
