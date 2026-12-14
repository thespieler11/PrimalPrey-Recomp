# Offline controller calibration diagnostic

## Verified

The [calibration tests](../../../Native/input/calibration_tests.cpp) and [driver audit](../../../Native/input/host_route_audit.cpp) passed in both MSVC x64 Release builds on EVE.

| Check | Observed result |
| --- | --- |
| 96 stick deadzones from 0% to 95% | Exact equality stayed centered. The next higher float required a one-point increase or hit the editor limit. |
| 91 trigger release values from 5% to 95% | Equality required a higher release point or hit the limit. The next lower float needed no change. |
| Chatter at 30, 60, 120 and 240 Hz | Alternating 19.9% and 20.1% stick travel suggested 21%. Alternating 39.9% and 40.1% trigger travel suggested 45%. |
| Isolated spike and spike during sustained drift | Both prompted a retest. Neither produced a numeric suggestion for the affected control. |
| Constant radius with reversed direction | Prompted a retest. |
| Invalid intervals, invalid axes, disconnect or sampled Select+Start | The interrupted measurement produced no recommendation. |

Synthetic XInput and virtual SDL reached Test through the paused recovery menu. With swapped sticks and unequal trigger thresholds, both produced the following guidance.

| Physical input | Simulated idle travel | Draft setting | Suggested setting |
| --- | ---: | ---: | ---: |
| Left stick, look | 20.7% | 15% | 21% |
| Right stick, movement | 31.7% | 30% | 32% |
| LT release | 32% | 25% | 35% |
| RT release | 56% | 50% | 60% |

The audit found no automatic edit or save. The [explicit preview](calibration-preview.md) checked the suggestions as one reversible draft edit. An overlay interruption cleared Test. Both drivers still required a fresh Resume after centering. All [18 timing trials](windows-offline.md) passed before and after the build. All corresponding CSV files matched by SHA-256.

## Not verified

No physical pad, live Steam keyboard observation, rendered menu, macOS build or game launch. The Windows output names matched the updated cross-build inventory. These diagnostics cannot distinguish a steadily held control from drift.

## Assumptions

The [idle check](../../../Native/input/idle_check.cpp) assumes a hands-off controller and uses two seconds of valid samples. The largest required adjustment must account for at least 200 ms in total. The allowed spread is 5% of full scale, measured as the diagonal of the sampled X/Y bounds for a stick and the travel range for a trigger. These provisional values affect guidance only. No press threshold changes automatically.

For an offline repeat on EVE, check the gaming lock before each build and test. Stop unless it returns `NOT_GAMING`. Build `calibration_tests` and `host_route_audit` in Release. Run `ctest --test-dir Native/input/build/eve-sdl -C Release -R "^idle_calibration$" -V --no-tests=error` and then the same command with `^recovery_drift$`. Repeat in `eve-default`.
