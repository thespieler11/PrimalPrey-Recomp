# Windows drift recovery diagnostic

## Verified

The [headless host audit](../../../Native/input/host_route_audit.cpp) passed in the default and SDL-enabled MSVC x64 Release builds. The selected controller reported the following values after 48 simulated polls at 60 Hz. The recovery highlight stayed on Cancel throughout those polls.

| Source | Left Y | Right X | LT | RT |
| --- | ---: | ---: | ---: | ---: |
| Synthetic XInput | 0.719993 | −0.309998 | 0.470588 | 0.619608 |
| Virtual SDL | 0.720001 | −0.309998 | 0.469985 | 0.619983 |

The D-pad reached Last Verified during drift. A simulated overlay and focus interruption cleared the selection highlight back to Cancel. Holding Confirm through the interruption did not choose a profile. After a fresh selection, Select+Start left the choice unchanged. South loaded the saved profile into Pause. The second, incomplete generation stayed empty.

The saved profile swapped the sticks. The physical left stick used a 0.15 look deadzone and the right used a 0.30 movement deadzone. LT release was 25% and RT release was 50%. In each row the host identified exactly one physical input that needed release and refused Resume.

| Simulated input with other controls at rest | Input identified |
| --- | --- |
| Both sticks at X 0.18 | Left stick |
| Right stick at X 0.24 and Y 0.20, radius about 0.312 | Right stick |
| Both triggers at 32% | LT |
| RT at 56%, below its 70% press threshold | RT |

Holding Confirm through release kept the session paused. Releasing and confirming again resumed without forwarding the held button to gameplay. The host supplied no analog hints during selection, interruption or gameplay.

Rebuilt the native timing fixture and ran the [18-trial offline reviewer](windows-offline.md) on fresh and archived recordings. All 18 corresponding CSV files matched by SHA-256. The reviewer summaries also matched.

## Not verified

No physical input, live Steam keyboard observation, game launch or rendered hints. The synthetic interruptions exercise the controller host only.

## Assumptions

The UI uses [the active profile for release hints](../CONTROLLER_PROFILES.md#showing-why-resume-is-blocked). Each run writes fixture settings to a fresh directory under the CTest build tree. On EVE check the gaming lock before each build and each test. Stop unless it reports `NOT_GAMING`. Build `host_route_audit` in Release and run `ctest --test-dir Native/input/build/eve-default -C Release -R "^recovery_drift$" -V --no-tests=error`. Repeat in `eve-sdl` to exercise both drivers.
