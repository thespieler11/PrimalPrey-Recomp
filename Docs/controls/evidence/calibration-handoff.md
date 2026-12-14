# Windows controller handoff diagnostic

## Verified

The [headless fixture](../../../Native/input/handoff_tests.cpp) passed in both directions on EVE. Each run started on one backend, switched to the other for Apply, returned to the original backend during gameplay and changed again during a simulated interruption. XInput used injected slot data. SDL used a virtual gamepad with hardware discovery disabled.

| Condition | Observed result |
| --- | --- |
| A button was released after switching during selection | The old gesture did not choose a controller. A held Confirm on arrival also required release and a new press. |
| Same or invalid backend requested | The same backend kept the draft. An invalid enum threw and preserved selection and Undo. |
| Disconnection or switch during preview | The host discarded the uncommitted preview, cleared raw readings and required a fresh pick. |
| Apply followed by handoff and disconnection | Generation 2 retained swapped sticks, movement and look deadzones of 32% and 21%, and trigger release thresholds of 45% and 50%. Explicit Resume produced no residual movement, camera delta, toggle or Mission action. |
| Select+Start, then overlapping focus and overlay interruptions | The pair paused gameplay. Clearing only one interruption kept discovery blocked. |
| A new reservation appeared before Apply | The host rejected the stale save. A disconnect discarded the conflicting edit and retained the applied calibration. |
| Recovery while switching | The prompt returned to Cancel. Choosing Last Verified restored generation 2. The earlier profile, calibrated profile and partial file were byte-identical to their original fixture contents. |

The [18 offline trials](windows-offline.md) passed on archived and fresh captures. Every corresponding CSV matched by SHA-256. The earlier [32 calibration combinations](calibration-preview.md) covered preview and discard. Apply and reload used separate fixtures.

## Not verified

No physical hardware, live Steam keyboard, game integration, rendered menu or macOS build was observed. A valid profile copied to `controls.partial` modeled an interrupted publication. No process was killed and no power loss was induced.

## Assumptions

The embedding application manages both adapters, polls one at a time and maintains one profile writer. See [adapter switching](../CONTROLLER_SESSION.md#changing-the-active-adapter). On EVE check the gaming lock before the build and again before the test. Stop unless it reports `NOT_GAMING`. Build the SDL-enabled Release target `handoff_tests` and run `ctest --test-dir Native/input/build/eve-sdl -C Release -R "^calibration_handoff$" -V --no-tests=error`. The log identifies the fresh fixture tree.
