# Idle calibration between polls

## Verified

A brief stick movement or trigger squeeze could end before the next poll. The idle test missed the peak and allowed a calibration preview based on the lower readings. The [controller host](../../../Native/input/controller_host.hpp) now forwards selected-pad events to the [idle check](../../../Native/input/idle_check.cpp) while sampling. Each event updates the range and peak with zero elapsed time. Only snapshots can add time to a proposed adjustment.

The [host regression](../../../Native/input/host_tests.cpp) held left X at 0.207 and RT at 0.44. Between polls, left Y reached 0.04 and RT reached 0.451, then both returned to their starting values.

| Result | Original | Updated | Updated with swapped sticks |
| --- | ---: | ---: | ---: |
| Left stick peak radius | 0.207 | 0.210829 | 0.210829 |
| RT peak travel | 0.440 | 0.451 | 0.451 |
| Calibration preview offered | Yes | No | No |

Both changes now produce Retest. A new, steady measurement still suggests 21% for the affected stick and 45% for RT. The test also checked that events from a second device were ignored, invalid values forced Retry, and later movement left completed readings unchanged.

The virtual SDL test moved all six axes to full travel and back between host polls. Both stick peaks exceeded 1.41, both trigger peaks exceeded 0.99 and all four readings reported zero seconds outside neutral. A Select+Start tap between polls interrupted a fresh measurement without leaving Test or editing the draft.

All 25 default and 27 SDL Release CTest checks passed, plus two timing and seven virtual recording tests. The offline reviewer passed all 18 trials and 1,552 paired samples on archived and fresh recordings. All 18 CSV hashes matched. Each Select+Start order produced one Pause per backend. The staged per-game layout scan found separate Select and Start outputs and zero suspect text matches.

### Local diagnostic logs

Paths are relative to the ignored `Native/input/build/` directory on EVE.

| Run | Path |
| --- | --- |
| Original | `eve-sdl/idle-events-before-3cdb9101e7cb41ee9fb80d02f1b29aa6.txt` |
| Default | `eve-default/idle-events-after-d089c39f153440a187aa9e9a653efd5f.txt` |
| SDL | `eve-sdl/idle-events-after-d452df57d6964edf8b8d6b4acc5f4d84.txt` |
| Timing | `eve-sdl/idle-events-timing-0ee21a87c9984a4d913de9ed1fb8c514.txt` |
| Recording | `eve-sdl/idle-events-recording-40a18cf121e0432db6da5ffeecace17e.txt` |
| Archived replay | `eve-sdl/replay-f12a1bdae5a540e69b1fd895b9ae9e9d.md` |
| Fresh replay | `eve-sdl/timed recordings 1jr9j297/diagnostic.md` |

## Not verified

No hardware gestures, Steam overlay observations, game launch or visual capture. XInput cannot report motion that starts and ends between its snapshots. Steam and the installed game were untouched.

## Assumptions

The host forwards SDL events in order before each poll. Each component uses the latest value received for the other axis. The resulting peak describes the reported sequence and may differ from simultaneous physical travel. Calibration still requires an explicit preview and Apply.
