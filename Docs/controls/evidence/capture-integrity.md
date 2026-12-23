# Controller recording integrity diagnostic

## Verified

The native recorder creates a separate directory for each trial. The five-trial keyboard reviewer previously accepted a complete `input.csv` even when a `stop.txt`, `pick.timeout` or `input.partial` sat beside it. Some recovery and joint reviews also accepted conflicting files. This could produce a passing report from an ambiguous folder.

The [shared recording checks](../../../Native/input/monitor_csv.py) now reject stopped, timed-out, pending and partial runs and mixtures of input, buttons and recovery captures. Only an input trial may have a series cue. A standalone input trial can still lack one. The recovery reviewer retains its detailed progress report for an unfinished capture. Raw sample readers remain available for diagnostics.

The retry planner rejects mixed folders even for a missed pick. The native retry reader rechecks retained folders before starting another recording. Keep all original files for diagnosis if a conflict appears.

| Synthetic regression | Before | After |
| --- | --- | --- |
| Five-trial review, full sheet and standalone recovery | 12 conflicts accepted | All 12 rejected without a passing report |
| Button sweep with invalid CSV and conflicting files | 6 header errors | All 6 identified the conflicting file first |

The [regressions](../../../Native/input/test_trials.py) used synthetic observations. Eight retry-planning cases covered additional captures in retained and timed-out runs. The virtual monitor also refused eight invalid retained folders before creating a new run. Both normal retry and valid standalone reviews still passed.

The archived and fresh offline replays each passed 18 trials with 1,552 paired samples. All 18 new CSV hashes matched the archive. Select alone produced Mission on release. Start alone and both orders and simultaneous Select+Start each produced one Pause on each backend. The staged gamepad scan found 16 bindings with separate Select and Start outputs and zero suspect text matches.

### Local logs

Paths are relative to the ignored `Native/input/build/` directory on EVE.

| Run | Diagnostic capture |
| --- | --- |
| Regression before | `eve-sdl/capture-integrity-before-6bcdb8718dff4e2f8412965c0360b7af.txt` |
| Regression after | `eve-sdl/capture-integrity-after-2c87eba32c8e40e1a7f9612fe0f1ea7b.txt` |
| 10 default CTest cases | `eve-default/capture-integrity-checks-d47b90a8198f4867a0f8c9a1a8049263.txt` |
| 11 SDL CTest cases | `eve-sdl/capture-integrity-checks-59b370952f544fd2a77d02fcd346bf1f.txt` |
| 2 timing tests | `eve-sdl/capture-integrity-timing-c1e76bcb9b864b4699c470a2d9ad857f.txt` |
| 7 virtual recording tests | `eve-sdl/capture-integrity-recording-7a2a02a03c6a439ea4eba7f467d99907.txt` |
| Archived review | `eve-sdl/replay-6f351e15978c4575b7ea321b260360c2.md` |
| Fresh review | `eve-sdl/timed recordings ytu2rler/diagnostic.md` |

## Not verified

No live Steam routing, physical gestures, keyboard visibility or game behavior was tested. Steam settings and the installed game were untouched. No visual capture.

## Assumptions

Reviewers receive the original run folders. A detached CSV cannot show whether a marker was left behind. Only an observer can confirm that Steam stayed in controller mode and its keyboard remained closed.
