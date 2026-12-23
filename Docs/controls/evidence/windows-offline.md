# Offline controller diagnostic

## Verified

All 18 synthetic trials matched the native recording checks.

| Trial | Synthetic XInput | Virtual SDL |
| --- | --- | --- |
| select | Mission on release | Mission on release |
| start | Pause once | Pause once |
| select-first | Pause once, sampled overlap 2.054 s | Pause once, sampled overlap 2.054 s |
| start-first | Pause once, sampled overlap 2.054 s | Pause once, sampled overlap 2.054 s |
| together | Pause once, sampled overlap 2.587 s | Pause once, sampled overlap 2.587 s |
| triggers | 23 samples with both triggers held | 23 samples with both triggers held |
| left | clockwise, peak 1.0000, other stick peak 0.0000 | clockwise, peak 1.0000, other stick peak 0.0000 |
| right | clockwise, peak 1.0000, other stick peak 0.0000 | clockwise, peak 1.0000, other stick peak 0.0000 |
| recovery | IDs 3 then 0, pair 1.938 s | IDs 18 then 19, pair 1.938 s |

## Not verified

Physical gestures, live Steam routing and keyboard visibility require separate observations.

## Assumptions

Inputs are the two output folders from one native timing fixture run. No live sheet is used.
