# Controller diagnostic for planned trials

## Verified

Before the change, synthetic observer sheets passed with a Select recording labeled Start, an XInput recording labeled SDL, or an unfinished `pick.pending`. The planner also kept a mislabeled recording after another trial timed out.

The [combined reviewer](../../../Native/input/check_trials.py) now checks the available cues before printing results, including during pre-recovery review. The [retry planner](../../../Native/input/prepare_retry.py) checks before creating a sheet. The [native monitor](../../../Native/input/trial_series.hpp) checks retained runs again before opening a controller for a retry. Swapped folders with unique IDs, an unfinished cue, an inconsistent backend, extra lines and invalid clocks stopped the corresponding synthetic tests. The five-pair observation review also withholds results until all five recordings pass.

Windows x64 Release rebuilt both `pad_monitor` and `timing_tests`. Eight targeted CTest suites, two timing tests and seven virtual recording tests passed. The rebuilt fixture matched the archived SHA-256 hashes for all 18 completed CSVs. The offline reviewer matched 1,552 pairs of samples across synthetic XInput and virtual SDL. Each Select+Start order produced one Pause. Select alone produced Mission on release. The staged layout inspection found separate Start and Select assignments.

Local diagnostics under ignored `Native/input/build/eve-sdl/` include

- `timed recordings e46ivykt/diagnostic.md` for the rebuilt fixture
- `replay-e318e6be121d4bd7a4335a51ebb0a953.md` for the archive
- `marker-regression-99f498c06e494ac7add8729f1b20c939.txt`
- `marker-timing-a9d0f0c66c294e6fa6a15bb75470db23.txt`
- `marker-recording-562843f3c0ad40daaebdb657988626f4.txt`

## Not verified

Steam keyboard visibility, physical controller mode, active layout and live input remain unobserved. No game or desktop capture was taken. A marker cannot establish pad identity or authenticate the recording.

## Assumptions

The native recorder writes one ASCII line with the backend, planned trial and remaining milliseconds. Completed trials expect 1 through 10,000. A missed pick can round down to zero at the deadline. Individual replacement picks lack a marker, so an observer must distinguish them from a planned recording with a missing file. Keep the original folders together and check the [monitor instructions](../MONITOR.md).
