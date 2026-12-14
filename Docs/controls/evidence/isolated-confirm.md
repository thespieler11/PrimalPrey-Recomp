# Paused controller input diagnostic

## Verified

With the prior session code, pressing D-pad Up and South together on Apply created `pad-profile-1` in an isolated test directory. A South tap reported between two idle samples also left calibration running. Both new regression tests failed before the production change.

The [session](../../../Native/input/controller.cpp) now consumes a mixed Confirm without acting on it. A held South must release before a fresh confirmation. Short presses reported by the event pump also count when checking for extra buttons. East retains Cancel priority, and tuning remains accessible with stick or trigger drift.

- The [menu test](../../../Native/input/menu_tests.cpp) tried ten buttons both as held inputs and as taps between polls. The directory stayed empty in all 20 cases. South alone then saved generation 1.
- The [virtual SDL host](../../../Native/input/host_tests.cpp) stayed on the Controls row of Pause when a D-pad tap came before or after South in the same event batch. A subsequent isolated South opened Controls.
- The [calibration tests](../../../Native/input/calibration_tests.cpp) required Retry for five short button taps. A short LB blocked preview across the 32 drift and stick orientation cases. A separate North still previewed eligible changes.

Windows x64 Release passed 24 default and 26 SDL CTest cases. Both native timing tests and seven virtual recording tests passed separately with a gaming check before each executable launch. The archived and rebuilt offline reviews each passed 18 trials and 1,552 paired samples. All 18 completed CSV hashes matched. Select alone produced Mission on release. Select first, Start first and simultaneous presses each produced one Pause per backend. The staged Xbox layout retained separate assignments and seven controller sources.

### Local captures

These diagnostic logs are under ignored `Native/input/build/`. No visual capture was needed.

| Run | Relative path |
| --- | --- |
| Before | `eve-sdl/digital-before-6182a3c55e22433395fb9951582051f0.txt` |
| Default | `eve-default/digital-after-e9d947ea615c42c1b58b3601c01200d2.txt` |
| SDL | `eve-sdl/digital-after-81b5820a91c34b5693525d87ddefefba.txt` |
| Timing | `eve-sdl/digital-timing-af3962c7ba1d429bb1d512a7806537c3.txt` |
| Virtual recording | `eve-sdl/digital-recording-cce4936dde6242c7854a8716f9880cef.txt` |
| Archive review | `eve-sdl/replay-6a50cff9f0aa4270ab43670acec8f28d.md` |
| Rebuilt review | `eve-sdl/timed recordings 0fonpzd6/diagnostic.md` |

## Not verified

Physical pad behavior, Steam routing, on-screen keyboard visibility and game integration remain unobserved. No Steam settings or real game files changed.

## Assumptions

South should confirm only when it is the sole digital button. Analog adjustment remains available to players correcting drift. SDL hosts forward events before polling. A snapshot-only backend cannot detect a tap completed entirely between samples.
