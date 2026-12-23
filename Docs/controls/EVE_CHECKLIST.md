# EVE handoff · real controller

## Verified

Mac tests used virtual SDL and synthetic XInput. Both [Windows x64 cross-builds](MAC_TESTS.md#windows-x64-cross-build-on-mac) linked. The staged [Gamepad layout](../../staged/controls/steam/README.md) keeps Select and Start separate. The joint review stopped on simulated keyboard popups, mode changes and duplicate responses.

EVE ran the MSVC x64 Release suites on 13 December. Default passed 19/19 and SDL passed 22/22. The [offline diagnostic](evidence/windows-offline.md) covers 18 simulated trials. It supplies no operator observations. [Replay from existing recordings](MONITOR.md#offline-replay-without-a-controller) requires no controller press.

## Not verified

Physical inputs and effective Steam routing remain open. **Stop on any keyboard popup, duplicate input or mode change.** Keep controller mode throughout. No game or Phase 1 run.

## Assumptions

- [ ] After gaming, confirm idle, build and test [Windows Release](MONITOR.md#repeat-offline). Check the original config and stock template. With Clint’s approval, save the private monitor shortcut’s layout, override and options. Apply Gamepad there only. Inspect extra, long, double and chord commands on both buttons. [Check an Xbox layout copy](../../staged/controls/steam/README.md#locating-commands-in-a-separate-layout) if available. Leave globals alone.
- [ ] **Series** — Use [`--xinput --series "H:\Controls Trials"`](MONITOR.md#eight-trials-in-one-launch) with a **new** folder. It creates [trials.csv](../../staged/controls/steam/trials.csv) with eight planned run IDs. Watch Steam continuously. If anything goes wrong, stop touching the pad and let the recorder time out.
- [ ] **Each row** — Keep both sticks and triggers at rest on every pad during selection. Press south alone for about a quarter second within ten seconds. Release starts five seconds of recording. Wait half a second, do one gesture within four seconds, then center. Space south taps about eight seconds apart. Keep all other pads idle.
- [ ] **Rows 1–5** — Select, Start, Select then add Start, Start then add Select, both together. Hold pairs about two seconds. Expect Mission once on standalone Select release, Pause once for each Start trial.
- [ ] **Rows 6–8** — Slowly squeeze LT, add RT, release LT then RT. Separately sweep left then right stick clockwise, slowly moving from center to up, around the rim back to up, then center.
- [ ] Record keyboard (`absent` or `seen`) and routing (`controller`, `changed` or `duplicate`) per row. Leave unknowns `unobserved`. Check `python Native/input/check_trials.py --expect xinput --before-recovery "H:\Controls Trials\trials.csv"`. With a terminal visible beside Steam, the [optional watcher](MONITOR.md#optional-disconnect-cue) runs this same check and can flag a missed pair before unplugging.
- [ ] **If a recording stops** — Keep the partial and read [stop.txt](MONITOR.md#diagnosing-an-interrupted-recording) if present. Investigate audit failures before any more input. A separate `pick.timeout` marker means no pick completed within ten seconds.
- [ ] **Only for a confirmed missed pick or gesture** — [Repeat affected rows together](MONITOR.md#retrying-only-missed-rows) with `python Native/input/prepare_retry.py --expect xinput "H:\Controls Trials\trials.csv"` or the SDL equivalent. Record both observations on attempted rows first. Use the printed shortcut options, observe each retry afresh, then use the new sheet for every check. Require a passing interim review before disconnecting.
- [ ] **Recovery** — Use [`--xinput --recover "H:\Controls Trials"`](MONITOR.md#integrated-host-recovery). Keep axes at rest. Press and release south twice, half a second apart, to pick and Resume. Hold Select, add Start after half a second, hold both for two seconds, release, tap south. If using the watcher, wait for **disconnect now**. On error leave the pad connected. Otherwise disconnect for two seconds, reconnect, repeat both south taps, then tap Select alone. Enter the new run ID and both observations in row 9 even for a timeout. The reviewer can diagnose a partial but always rejects it.
- [ ] Run `python Native/input/check_trials.py --expect xinput "H:\Controls Trials\trials.csv"`. After a pass, repeat both launches with `--sdl` in `H:\SDL Trials` on the same pad and layout, using `--expect sdl` for the interim review. For the [joint review](MONITOR.md#reviewing-the-complete-set), use `python Native/input/check_trials.py "H:\Controls Trials\trials.csv" --sdl "H:\SDL Trials\trials.csv"`. After both pass, an [optional 20-second sweep](MONITOR.md#optional-button-sweep) covers the other buttons.
- [ ] Restore the saved layout, override and options even on failure. Report build, pad, connection, layout, backend, slot or ordinal, run IDs and first failure. Keep partial runs locally.
