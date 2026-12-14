# Undo for held controller adjustments

## Verified

The Controls menu used to overwrite its Undo value on every repeat. A one-second hold at 60 Hz made eight steps on an unrestricted setting, but Undo reversed only the last step. The menu now saves the draft on the first change and keeps it through automatic repeats.

The [menu regression](../../../Native/input/menu_tests.cpp) tested ten settings in both directions using the D-pad and movement stick with both stick assignments. The cases covered both deadzones, both camera speeds, both response curves and all four trigger thresholds. Before the change, all 80 cases left part of the adjustment in place. Afterward, all 80 restored the exact starting value, including fractional deadzones, and preserved an earlier inversion edit. Separate tests verified a reversal and a new hold after release.

In the [virtual SDL host](../../../Native/input/host_tests.cpp), a stick hold moved the draft deadzone from 20% to 28%. Select+Start stopped the adjustment. Keeping the stick deflected for 60 more polls left the draft at 28%. After centering, the next hold reached 36%. One Undo returned to 28%. The applied profile remained at 20% and no generation was saved.

Both Release builds passed their checks (25 default and 27 SDL CTest cases, two timing tests and seven virtual recording tests). The archived and fresh offline reviews each passed 18 trials and 1,552 paired samples. All 18 CSV hashes matched. Both simulated backends reported one Pause for each Select+Start order. The staged gamepad scan found separate Select and Start outputs and zero suspect text matches across 16 bindings.

### Local diagnostic logs

Paths are relative to the ignored `Native/input/build/` directory on EVE.

| Run | Path |
| --- | --- |
| Before | `eve-default/held-undo-before-1d9e27b1f8404d42a6e79bd474b382a7.txt` |
| Default | `eve-default/held-undo-after-aa663b86c9ec4522844d55ced1592c3e.txt` |
| SDL | `eve-sdl/held-undo-after-a7bff9ed39b5457ea6abebeaa4a395e6.txt` |
| Timing | `eve-sdl/held-undo-timing-ece632b741a04e8ba7c26eb34445ba68.txt` |
| Recording | `eve-sdl/held-undo-recording-68f1553b1ad2414ebca22b54c19f8101.txt` |
| Archived review | `eve-sdl/replay-c8ffa4aa310145e4bd21a73a75c7b176.md` |
| Fresh review | `eve-sdl/timed recordings ylfk0eyi/diagnostic.md` |

## Not verified

No physical controller, live Steam keyboard visibility, game integration or visual capture. No Steam or game settings were changed.

## Assumptions

One continuous menu direction counts as one edit. The menu identifies a fresh same-direction hold after a sampled release. A release and re-press entirely between polls can look like one hold. Undo remains one level deep.
