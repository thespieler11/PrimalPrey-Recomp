# Windows controller recovery prompt diagnostic

## Verified

The [headless controller test](../../../Native/input/recovery_prompt_tests.cpp) passed in both MSVC x64 Release builds on EVE. It supplied synthetic XInput samples through the normal driver and controller selection path. The test rejected any gameplay frame or unpaused tick.

| Situation | Observed behavior |
| --- | --- |
| Generation 2 became readable while generation 1 was highlighted | Confirm refreshed the choices and highlighted Cancel. Holding south loaded neither copy. A new choice loaded generation 2 into Pause without creating generation 3. |
| No generation was readable | Last Verified was absent. A second incomplete directory invalidated the pending Defaults choice. South with another face button could not confirm. |
| Player chose Defaults again | No save appeared until Apply. The edited movement deadzone reopened at .21 in generation 6. Directories 3 and 5 remained empty. |
| Nested overlay and focus interruptions, then controller loss | The highlight returned to Cancel. Reselecting the pad left recovery pending. East cancelled and a later confirmation could not resume gameplay. |

The [host audit](../../../Native/input/host_route_audit.cpp) also drove synthetic XInput and virtual SDL through Last Verified. Select+Start left the choice unchanged. Holding Confirm after recovery kept the session paused. The [migration replay](profile-migration.md) preserved all recovery files and passed six cross-backend round trips. The [offline timing replay](windows-offline.md) passed 18/18 without a controller press.

## Not verified

These are input and storage diagnostics. No rendered recovery page, return to a running launcher, live Steam keyboard observation, physical controller or game launch was involved. The simulated late save used a fixture file. Cross-process locking and power loss remain untested.

## Assumptions

Use one writing process and [the interactive startup policy](../CONTROLLER_PROFILES.md#controller-recovery). The host handles cancellation by leaving the session. For an offline repeat, check EVE's lock before each build and test. Stop unless it reports `NOT_GAMING`. Build `recovery_prompt_tests` and `host_route_audit` in Release. Run `ctest --test-dir Native/input/build/eve-default -C Release -R "^recovery_prompt$" -V --no-tests=error` and repeat in `eve-sdl`. Run `python Native/input/replay_migration.py` for the separate SDL and XInput recovery check.
