# XInput slot read diagnostic on EVE

## Verified

The [slot reader](../../../Native/input/xinput_pad.hpp) previously returned the same disconnected Pad for a vacant slot and a failed read. An error in an otherwise empty slot could leave the visible list unchanged while another controller completed selection. The [game driver](../../../Native/input/controller_driver.hpp) and [diagnostic recorder](../../../Native/input/monitor_recording.hpp) now use the same status decoder.

| Result | During selection | After selection |
| --- | --- | --- |
| Successful read | Include the pad in the scan | Update only the chosen pad |
| Device absent | Skip the vacant slot | Clear selection and pause |
| Other read error | Discard the scan and pending press | Clear the last sample, selection and pending input, then pause |

The [driver tests](../../../Native/input/driver_tests.cpp) passed all 48 combinations of four candidate slots, four failed slots and three sample positions (neutral, South down and South release) in both Windows Release builds. After each rejected gesture, a clean pick and separate Resume succeeded. A further error on the selected slot while Select was pending produced no frame. Holding South through rediscovery did not select the pad. A fresh selection and Resume produced no stale action, and the next Select+Start paused the host.

All 24 default and 26 SDL CTest entries run individually passed. The two additional SDL suites ran directly with a gaming check before each child process. Both timing tests and all seven virtual monitor tests passed. The recorder stopped on unreadable slots during both selection and recovery. It did not treat either error as evidence of a disconnect.

The archived and fresh offline reviews each passed 18 trials and 1,552 paired samples. All 18 fresh CSV hashes matched the archive. The simulated sessions emitted one Pause for Select first, Start first and simultaneous input. The staged layout retained separate Select and Start assignments.

### Local diagnostic captures

Paths are relative to the ignored `Native/input/build/` directory.

- `eve-default/controller_drivers-452b086cf71445a7beacc47a6474a30e.txt`
- `eve-sdl/controller_drivers-948bb57e030041c58efd336dc2c2f220.txt`
- `eve-default/slot-regression-fa6956bd8e4f4aa689d13553f5d60b3b.txt`
- `eve-sdl/slot-regression-7ff74f4d99ca4f02ac5be2b3c16067a1.txt`
- `eve-sdl/slot-timing-886a416ab1174dd7a42fb5883bee97c4.txt`
- `eve-sdl/slot-recording-f851bbf6d18b4621a0e7285a51322c61.txt`
- `eve-sdl/timed recordings 0ph8oygj/diagnostic.md` and the error records in `slot/pad-26/stop.txt` and `slot/pad-27/stop.txt` beneath that recording directory

## Not verified

The tests injected status codes and virtual events. No physical controller, Steam overlay, live keyboard visibility, real driver fault or game session was observed. No visual capture was taken.

## Assumptions

Custom discovery readers report unknown state with `std::nullopt`. Returning a disconnected Pad asserts that the slot was read and found vacant. The first failed slot is available through `failedSlot()` until the next tick. The integration host should explain the interruption and wait for a complete scan. No desktop fallback, automated Resume or Steam configuration change is part of this path.
