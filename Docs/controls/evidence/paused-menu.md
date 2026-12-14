# Paused controller menu diagnostic

## Verified

The Windows Release tests reproduced two failures. A brief virtual Guide press allowed a coincident South press to resume play. A Select tap delivered between snapshots allowed West to start idle calibration. The [session](../../../Native/input/controller.cpp) now disarms the menu on unmapped SDL button presses and holds. The [idle check](../../../Native/input/idle_check.cpp) now respects the same release requirement.

| Test | Result after the change |
| --- | --- |
| [Virtual SDL driver](../../../Native/input/driver_tests.cpp) | Two quick Guide taps and a held Guide blocked Resume. Releasing Guide while holding South kept the host paused. |
| [Controller host](../../../Native/input/host_tests.cpp) | Twelve combinations protected a pending move deadzone edit. The draft stayed at .21 and the applied value at .20 until an isolated Apply. An extra event from a different pad did not block that Apply. |
| [Calibration](../../../Native/input/calibration_tests.cpp) | Brief Select, Start and unmapped button events blocked a coincident start and interrupted active sampling. A held extra button also interrupted the check. A fresh West press and two seconds at rest completed it. |
| [Controller profiles](../../../Native/input/profile_tests.cpp) | 372 allowed assignments, 694 refused and 4,096 ordered alias checks passed. |

All 24 default and 26 SDL CTest entries run individually passed. The other two SDL suites ran directly with gaming checks before each child process. Both timing tests and all seven virtual recording tests passed.

The archived and fresh offline reviews passed 18/18 with all 1,552 paired samples matching on each run. All 18 fresh CSV hashes matched the archive. Select+Start produced one Pause per simulated session in either order and together. The staged layout still had separate assignments.

### Local capture paths

These logs are under the ignored `Native/input/build/eve-sdl/` directory unless indicated otherwise.

- Initial failures in `controller_drivers-6498c35796a248caa4ec6ac6f9ff6d3c.txt` and `idle_calibration-498b66cf29df4ae6a96e0f25e15b970a.txt`
- Passing checks in `controller_drivers-01f555d8bd29471f8a209d61baeac381.txt`, `idle_calibration-7806160141394b21aa75cdb92ce6d02f.txt`, `controller_host-e1d2577007514944a88e97abab0aa49b.txt` and `controller_profiles-3dd7d94c6a2244b8aca888bb693984a3.txt`
- `menu-regression-136dd2b47b214c52af11d6e8ac0f5c40.txt` and `Native/input/build/eve-default/menu-regression-b2b651a65a5f4121874adf15358be57d.txt`
- `menu-timing-10d6b6b476ac44f4888ab7f109d02860.txt`, `menu-recording-43ed2d9115794f2d9c8221697233a2ec.txt` and `timed recordings _t8w0k8y/diagnostic.md`

## Not verified

No physical controller, real Steam overlay, keyboard visibility, live game pause or rendered menu was tested. No visual capture was taken. The session cannot prevent Steam from handling a shortcut upstream.

## Assumptions

The host forwards both joystick and gamepad events before each SDL poll. A tap invisible to both the event stream and the snapshot cannot be detected. The reserved button rule covers the selected pad's paused menu. It leaves gameplay bindings and controller mode unchanged.
