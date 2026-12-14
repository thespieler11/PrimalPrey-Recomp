# EVE handoff · real controller

## Verified

The [eight-run reviewer](../../Native/input/check_trials.py) passed synthetic XInput and SDL sets on Mac. Two virtual SDL pads exercised the picker. The staged [Gamepad layout](../../staged/controls/steam/README.md) keeps Select and Start separate.

## Not verified

Windows builds of these changes, actual pad identity, effective Steam bindings and keyboard visibility remain open. **Stop on any keyboard popup, duplicate input or unexpected mode change.** For a popup, inspect [private layout copies](../../staged/controls/steam/README.md#locating-commands-in-a-separate-layout) offline. Keep controller mode throughout. No game or Phase 1 run here.

## Assumptions

- [ ] After gaming, the lead confirms idle, builds and tests [Windows Release](MONITOR.md#repeat-offline), then checks the original config and stock layout. After Clint approves, save the private monitor shortcut’s layout, override and options. Apply Gamepad only there. Check both buttons for extra, long, double and chord commands. Leave global settings alone.
- [ ] Copy [trials.csv](../../staged/controls/steam/trials.csv) into a fresh local trials folder. Use [shortcut options](MONITOR.md#private-shortcut-recording) such as `--xinput --record "H:\Controls Trials" pick`. On each launch rest the pad, then press and release south alone within ten seconds. Wait half a second. Complete one trial within the next four seconds and finish centered.
- [ ] **Five launches** — Select alone, Start alone, Select then add Start, Start then add Select, both together. Hold each pair for about two seconds. Expect Mission once on standalone Select release, Pause once for every Start trial and no other session action. Watch Steam throughout.
- [ ] **Three launches** — Slowly squeeze LT, add RT, release LT then RT. Separately sweep each stick from center to up, clockwise around the rim back to up, then center. Keep the other controls at rest.
- [ ] Enter each `pad-…` folder and keyboard result (`absent`, `seen` or `unobserved`) immediately. Review with `python Native/input/check_trials.py "H:\Controls Trials\trials.csv"`. Repeat in a separate folder with `--sdl` and the same pad. Keep results separate.
- [ ] Restore the saved layout, override and launch options even after a failure. Report build, pad model, connection, layout, backend, slot or ordinal, run IDs and first failure. Retain partial runs locally. Recheck launcher transitions and disconnect → pause → neutral → explicit Resume only in a future approved host.
