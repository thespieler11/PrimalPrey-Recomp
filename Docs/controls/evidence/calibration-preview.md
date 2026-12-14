# Controller calibration preview and restart diagnostic

## Verified

Both MSVC x64 Release builds passed the [calibration tests](../../../Native/input/calibration_tests.cpp). All 16 combinations of affected sticks and triggers ran with the stick swap off and on. The 32 cases preserved unchanged settings, ignored a short Start press followed immediately by north, and discarded edits without saving.

The [host audit](../../../Native/input/host_route_audit.cpp) exercised synthetic XInput and virtual SDL. Select+Start with north and a held north through release left the draft untouched. A fresh north press previewed four increases. The draft then reported centered sticks and released triggers while the active settings still blocked Resume. A second idle check offered no further increase. One Undo restored all four original values. A trigger beyond its limit blocked a partial preview.

The [restart replay](../../../Native/input/replay_migration.py) used a separate pair of profiles with swapped sticks and different yaw speeds. An overlay interruption discarded the first preview. Next, Undo preserved an earlier manual inversion edit. A fresh preview followed by Apply saved generation 2.

| Setting | Original | Saved and reopened |
| --- | ---: | ---: |
| Movement deadzone | 20% | 32% |
| Look deadzone | 16% | 21% |
| LT release | 40% | 45% |
| RT release | 40% | 50% |
| Both press thresholds | 55% | 55% |

The replay compared both generations against independently encoded expected bytes, exchanged the actual histories, and opened them in a new process. Virtual SDL loaded the XInput profile at 215 degrees per second. Synthetic XInput loaded the SDL profile at 245. Both retained the remap and Crouch toggle, accepted the calibrated idle position, required explicit Resume and paused on Select+Start. Reload left both histories intact.

All [18 offline trials](windows-offline.md) passed on archived and freshly generated recordings. Each corresponding CSV matched by SHA-256.

## Not verified

No physical controller input, live Steam keyboard observation, rendered UI or game launch. A staged layout and synthetic recordings cannot establish what the Steam client does with a physical chord.

## Assumptions

The [controller Test page](../CONTROLLER_PROFILES.md#previewing-calibration-changes) uses north for explicit preview and retains one undo point. Use a private profile directory with one writer. For an offline repeat on EVE, check the gaming lock before every build and test. Stop unless it reports `NOT_GAMING`. Build the Release targets `host_route_audit` and `calibration_tests`, then run the `idle_calibration` and `recovery_drift` CTests individually. Run `python Native/input/replay_migration.py` with the SDL build under `Native/input/build/eve-sdl`. It checks the lock before each native launch.
