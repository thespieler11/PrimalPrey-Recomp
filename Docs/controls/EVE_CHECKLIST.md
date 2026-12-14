# EVE handoff · real controller

## Verified

The [nine-run reviewer](../../Native/input/check_trials.py) checked both synthetic sets together on Mac and refused a second XInput set in place of SDL. Synthetic reports of a popup, mode change or duplicate response on SDL recovery each stopped the joint review. Virtual SDL pads exercised selection, Pause and reconnect. Recovery review checks raw axes even while paused. The staged [Gamepad layout](../../staged/controls/steam/README.md) keeps Select and Start separate.

## Not verified

Windows builds of these changes, actual pad identity, effective Steam bindings and keyboard visibility remain open. **Stop on any keyboard popup, duplicate input or unexpected mode change.** For a popup, inspect [private layout copies](../../staged/controls/steam/README.md#locating-commands-in-a-separate-layout) offline. Keep controller mode throughout. No game or Phase 1 run here.

## Assumptions

- [ ] After gaming, the lead confirms idle, builds and tests [Windows Release](MONITOR.md#repeat-offline), then checks the original config and stock layout. After Clint approves, save the private monitor shortcut’s layout, override and options. Apply Gamepad only there. Check both buttons for extra, long, double and chord commands. For an Xbox VDF copy, [trace the pair and check the layout](../../staged/controls/steam/README.md#optional-read-only-per-game-comparison). Leave global settings alone.
- [ ] Copy [trials.csv](../../staged/controls/steam/trials.csv) into a fresh local trials folder. Record the folder, keyboard and routing after every run, even recovery. Use [shortcut options](MONITOR.md#private-shortcut-recording) such as `--xinput --record "H:\Controls Trials" pick`. On the first eight launches rest the pad, then press and release south alone within ten seconds. Wait half a second. Complete one trial within the next four seconds and finish centered.
- [ ] **Five launches** — Select alone, Start alone, Select then add Start, Start then add Select, both together. Hold each pair for about two seconds. Expect Mission once on standalone Select release, Pause once for every Start trial and no other session action. Watch Steam throughout.
- [ ] **Three launches** — Slowly squeeze LT, add RT, release LT then RT. Separately sweep each stick from center to up, clockwise around the rim back to up, then center. Keep the other controls at rest.
- [ ] **Recovery** — Switch to [`--xinput --recover "H:\Controls Trials"`](MONITOR.md#integrated-host-recovery). Keep sticks and triggers at rest throughout. Tap south twice with a pause between taps for pick and Resume. Hold Select, add Start for two seconds, release, then tap south. Disconnect at rest for two seconds and reconnect. Repeat the two south taps, then tap Select alone.
- [ ] Enter `absent` or `seen` for keyboard. Enter `controller` for gamepad only with no duplicate response, `changed` for a mode switch or `duplicate` for doubled input. Leave unknowns `unobserved`. Stop on any issue.
- [ ] Use the same build for recording and review. Check all nine with `python Native/input/check_trials.py "H:\Controls Trials\trials.csv"`. Repeat with `--sdl` in `H:\SDL Trials` on the same pad and layout. Append `--sdl "H:\SDL Trials\trials.csv"` to the review command for the [18-run comparison](MONITOR.md#reviewing-the-complete-set).
- [ ] For the other buttons, an [optional 20-second sweep](MONITOR.md#optional-button-sweep) is available after a pass. Restore the saved layout, override and launch options even after a failure. Report build, pad model, connection, layout, backend, slot or ordinal, run IDs and first failure. Retain partial runs locally. Launcher transitions and gameplay still need a separately approved test.
