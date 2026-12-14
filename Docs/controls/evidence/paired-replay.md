# Paired controller replay diagnostic

## Verified

The [offline reviewer](../../../Native/input/replay_trials.py) passed 18 completed trials in the archived Windows fixture and again in a fresh run. All 18 new CSVs matched their archived SHA-256 values. The reviewer matched 1,552 samples per backend, comprising eight sets of 152 samples and 336 recovery samples.

| Gesture | Synthetic XInput and virtual SDL session result |
| --- | --- |
| Select alone | Mission on release |
| Start alone | One Pause |
| Select first, then Start | One Pause with 2.054 seconds of sampled overlap |
| Start first, then Select | One Pause with 2.054 seconds of sampled overlap |
| Both together | One Pause with 2.587 seconds of sampled overlap |
| Recovery | 1.938 seconds of overlap, selection loss, a fresh pick and Mission after the final Select release |

The previous reviewer accepted four in-memory changes because the individual trials still passed. These were a 1 ms timing shift in the simultaneous press, changed trigger travel, a stick offset inside the deadzone and a different device count. The new reviewer rejected each before printing a report. The [regression tests](../../../Native/input/test_timing.py) also cover a changed SDL instance, a recovery clock shift, a recovery axis change, mismatched pick windows and a missing recovery sample.

Both native timing tests and 12 targeted regression checks passed. The separate live reviewer tests used simulated observations. Each of the 18 rows blocked review when marked for a keyboard popup, a mode change or duplicate input. The staged Xbox layout still had separate Select and Start outputs and zero desktop command matches across 16 binding properties.

### Local diagnostic captures

Under the ignored `Native/input/build/eve-sdl/` directory, the fresh report is `timed recordings xds5pacp/diagnostic.md`. The test logs are `timing-review-12b6bb99af7549aeb2a1084530f27feb.txt` and `paired-regression-36e69a74d7794f51b77cfeade045f714.txt`. No visual capture was taken.

## Not verified

No physical press, live Steam configuration, keyboard visibility or gameplay was observed. A simulated Pause cannot establish what Steam displays. The offline reviewer does not fill in human observations.

## Assumptions

The [native fixture](../../../Native/input/timing_tests.cpp) drives two endpoints on each backend with the same synthetic clock. Its eight isolated picks stay on slot 3 and SDL index 1. Recovery initializes new virtual SDL pads and switches XInput from slot 3 to slot 0. These expectations apply only to the synthetic fixture.

Timestamps, action and button masks, pause state and menus must match exactly. Device IDs are local to each backend. The reviewer compares selection presence and validates each backend's IDs separately. It compensates for SDL's inverted signed Y range before checking the normalized values. Trigger differences may reach .000032 from virtual axis conversion and CSV precision. Movement and rotation allow .0002 units and .0005 degrees per step respectively for scaling and rounding. The original per-trial checks still run first.
