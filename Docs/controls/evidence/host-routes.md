# Host route diagnostic

## Verified

Each of the 21 original rows below has a distinct command field and an empty second field.
All host outputs matched the staged ledger in three traces.

| Config line | Original input | Controller gesture | Observed action |
| ---: | --- | --- | --- |
| 20 | r | X | LegacyR |
| 21 | q | A in gameplay | LegacyQ |
| 22 | f | Right stick click | LegacyF |
| 23 | e | Y | LegacyE |
| 24 | 1 | LB held + radial slot 1 | Slot1 |
| 25 | 2 | LB held + radial slot 2 | Slot2 |
| 26 | 3 | LB held + radial slot 3 | Slot3 |
| 27 | 4 | LB held + radial slot 4 | Slot4 |
| 28 | 5 | LB held + radial slot 5 | Slot5 |
| 29 | 6 | LB held + radial slot 6 | Slot6 |
| 30 | 7 | LB held + radial slot 7 | Slot7 |
| 31 | 8 | LB held + radial slot 8 | Slot8 |
| 32 | 9 | LB held + radial slot 9 | Slot9 |
| 33 | 0 | LB held + radial slot 10 | Slot10 |
| 34 | m | D-pad left | LegacyM |
| 35 | c | RB held + radial slot 1 | LegacyC |
| 36 | x | RB held + radial slot 2 | LegacyX |
| 37 | i | RB held + radial slot 3 | LegacyI |
| 38 | b | D-pad right | LegacyB |
| 39 | t | RB held + radial slot 4 | LegacyT |
| 40 | n | RB held + radial slot 5 | LegacyN |

## Not verified

Original gameplay effects, hardware input, Steam routing and keyboard visibility remain open.

## Assumptions

The default build uses synthetic XInput. The SDL build adds a virtual SDL gamepad.
The original input names identify rows only. No original commands were executed.
