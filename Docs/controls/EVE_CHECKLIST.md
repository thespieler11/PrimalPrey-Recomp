# EVE handoff · real controller

## Verified

Mac tests used virtual SDL and synthetic XInput. The staged [Gamepad layout](../../staged/controls/steam/README.md) keeps Select and Start separate. The joint review stopped on simulated keyboard popups, mode changes and duplicate responses.

## Not verified

Windows builds, physical inputs and effective Steam routing remain open. **Stop on any keyboard popup, duplicate input or mode change.** Keep controller mode throughout. No game or Phase 1 run.

## Assumptions

- [ ] After gaming, confirm idle, build and test [Windows Release](MONITOR.md#repeat-offline). Check the original config and stock template. With Clint’s approval, save the private monitor shortcut’s layout, override and options. Apply Gamepad there only. Inspect extra, long, double and chord commands on both buttons. [Check an Xbox layout copy](../../staged/controls/steam/README.md#locating-commands-in-a-separate-layout) if available. Leave globals alone.
- [ ] Copy [trials.csv](../../staged/controls/steam/trials.csv) into a fresh local folder. After each launch record the run folder, keyboard (`absent` or `seen`) and routing (`controller`, `changed` or `duplicate`). Leave unknowns `unobserved`. Watch Steam throughout.
- [ ] Use `--xinput --record "H:\Controls Trials" pick`. Each launch, press and release south alone within ten seconds. Wait half a second, perform one trial within four seconds, then center.
- [ ] **Five launches** — Select, Start, Select then add Start, Start then add Select, both together. Hold pairs about two seconds. Expect Mission once on standalone Select release, Pause once for each Start trial.
- [ ] **Three launches** — Squeeze LT, add RT, release LT then RT. Separately sweep each stick clockwise from up back to up.
- [ ] **Recovery** — Use [`--xinput --recover "H:\Controls Trials"`](MONITOR.md#integrated-host-recovery). Keep axes at rest. Tap south twice separately to pick and Resume. Hold Select, add Start for two seconds, release, tap south. Disconnect for two seconds, reconnect, repeat both south taps, then tap Select alone.
- [ ] Run `python Native/input/check_trials.py "H:\Controls Trials\trials.csv"`. Repeat with `--sdl` in `H:\SDL Trials` on the same pad and layout. Append `--sdl "H:\SDL Trials\trials.csv"` to the [review command](MONITOR.md#reviewing-the-complete-set). After a pass, an [optional 20-second sweep](MONITOR.md#optional-button-sweep) covers the other buttons.
- [ ] Restore the saved layout, override and options even on failure. Report build, pad, connection, layout, backend, slot or ordinal, run IDs and first failure. Keep partial runs locally.
