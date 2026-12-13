# Phase 1 test guide

Double-click [Play-Test.cmd](Play-Test.cmd) and choose one profile. Leave the console open until the game exits. Each profile keeps its own progress between launches. The launcher uses the installed Python 3.11 and psutil 7.2.2. The game runs as a normal Windows program and may share registry or user-folder state across copies.

| Key | Copy | Initial difference from supplied config |
| --- | --- | --- |
| 1 | baseline | None |
| 2 | windowed | gfx_fullscreen 0 |
| 3 | stereo | snd_3denabled 0 |
| 4 | silent | snd_enabled 0 |

The wrapper retains its own fullscreen preference. Confirm the effective display mode visually. Saved options can change on exit. Compare the run's before.json and config.cfg in pre-launch.zip before attributing differences to a setting.

## Repeatable route

1. Use the same test name, mission, map and route each time. Start on baseline. Record the last successful action, time, symptoms and whether audio and input continued. Exit normally and check progress after relaunch.
2. Repeat three times for 20 minutes each. Include movement, pause and resume, returning to the menu and entering the gallery. Test five focus switches separately. Record stalls even if Windows reports the window as responsive.
3. If the issue repeats, compare the matching single change for equal time. Return to baseline to confirm. Use windowed for display problems, stereo for sound and silent as a separate audio control. Keep the desktop refresh unchanged during this comparison.
4. After a candidate fix, follow the longer [release checks](STABILITY-PLAN.md). A sampled window hang can also mean a slow load. Process memory cannot establish a leak without comparable repeated cycles.

Run these from the project directory in PowerShell for labeled sessions, a control without live sampling, a summary, or tests.

~~~powershell
python diagnose.py baseline --route "map 1 repeat 1"
python diagnose.py baseline --control --route "map 1 control"
python report.py
python -m unittest -v test_phase1
~~~

## Evidence and recovery

- Lab/original.zip and Lab/manifest.json preserve the supplied installation. Keep them and Lab/runs private. The archive is on the same drive and cannot protect against disk loss.
- Lab/runs contains one folder per session. session.json records build, exit code and changed paths. samples.csv tracks elapsed time, private bytes, working set, handles, threads, cumulative CPU seconds and visible-window status. Module snapshots show DLL paths. A hung sample also saves per-thread CPU times, without stacks. events.txt checks recent matching Application events after exit. Windows may log a failure later or omit it.
- To recover without overwriting progress, close the game, rename only the affected Lab/profiles subfolder to a unique archive name, then run python baseline.py. It restores missing profiles after verifying the original. Copy known-good progress files from that profile's pre-launch.zip into the fresh copy if needed. Preserve the archived profile until progress is confirmed. The launcher never restores files over the original installation.
- Run python report.py after closing the game to refresh Lab/report.md. Pending can indicate an interrupted launcher. A nonzero exit needs investigation alongside events and observations.
- No frame capture, registry tracking or crash dump service is enabled. Use the same scene and conditions for resource comparisons. Never treat idle samples as an endurance pass.
