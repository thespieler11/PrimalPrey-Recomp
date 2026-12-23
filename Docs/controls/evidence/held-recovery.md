# Pause and Settings while waiting for neutral

## Verified

After Resume, holding Confirm could prevent a new Select+Start gesture from pausing. The controller session waited for every digital input to be released together. Now each shortcut becomes available after its own sampled release. A fresh Start requests Pause. A fresh D-pad down requests Settings, with priority when both are new. The return frame contains only the requested action. Gameplay still waits for neutral.

The separate desktop session checks each key against the held state supplied on entry. Fresh Pause or Settings presses work during the neutral wait. Repeats and duplicate downs remain suppressed. The test maps F1 to Settings only for that fixture. Its default remains Help.

| Synthetic regression | Missed before | Missed after |
| --- | ---: | ---: |
| Controller snapshots and queued taps | 48 of 48 | 0 of 48 |
| Desktop key events | 74 of 74 | 0 of 74 |

The [controller matrix](../../../Native/input/controller_tests.cpp) held one of 12 other digital buttons along with stick and trigger deflection. It then tried both shortcuts with Select held through a snapshot or a queued tap. Additional cases checked stale Start, stale D-pad down, simultaneous fresh presses and clearing the release history on Resume.

The [virtual SDL host](../../../Native/input/host_tests.cpp) held Confirm after Resume. Select first, Start first and simultaneous overlap all returned to Pause. Holding Confirm did not resume play again. The [desktop checks](../../../Native/input/tests.cpp) covered all 37 starting inputs with each shortcut, including a release and fresh tap before the next update. In-memory SDL events from another window and key repeats did not pause the session.

All 25 default and 27 SDL Release CTest cases passed, plus two timing and seven virtual recording tests. The archived and fresh offline reviews each passed 18 trials and 1,552 paired samples. All 18 CSV hashes matched. The staged per-game scan found separate Select and Start outputs and zero suspect text matches across 16 binding properties.

### Diagnostic logs

Paths are relative to the ignored `Native/input/build/` directory on EVE.

| Run | Path |
| --- | --- |
| Before | `eve-default/held-recovery-before-023970f87c654233b8d8fb1e3eedadf9.txt` |
| Default | `eve-default/held-recovery-after-be29fd7407a4404fa7725a469c17a4ef.txt` |
| SDL | `eve-sdl/held-recovery-after-9064cb7d6f064d1b98fa010f1e17e849.txt` |
| Timing | `eve-sdl/held-recovery-timing-d8d945105001433a81b48b9179090daf.txt` |
| Recording | `eve-sdl/held-recovery-recording-3b5075e6a7bf46828994978ab808f1ec.txt` |
| Archived replay | `eve-sdl/replay-614690b2e10545c396e871c98d1b541e.md` |
| Fresh replay | `eve-sdl/timed recordings x8us5zey/diagnostic.md` |

## Not verified

No live Steam routing, keyboard overlay, hardware input or game integration was tested. No visual capture. No controller settings or game files changed.

## Assumptions

A controller shortcut held on the first gameplay poll may be stale. Release it before pressing again. Desktop mode requires an accurate initial held-key snapshot. All desktop tests used local data structures. Controller mode remains independent of the desktop adapter.
