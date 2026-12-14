# Headless controls tests on macOS

## Verified

The standalone target runs without a game, viewer, Steam or Unity. The Mac monitor accepts only `--virtual`. It sets process-local hints to disable SDL HIDAPI, IOKit, MFi, DirectInput, XInput, GameInput, Raw Input and Windows.Gaming.Input in fixture mode, attaches a local SDL virtual gamepad and emits CSV to stdout by default. With `--record <existing-directory>` it saves raw and session data together in a fresh run folder. With `--recover <existing-directory>` it exercises the integrated host and writes a separate `recovery.csv`. Live enumeration and PNG output stay Windows-only.

The shared decoder tests enumerate all 65,536 XInput button masks, including both reserved bits. In SDL builds the corresponding synthetic SDL button callbacks must also match the expected 14 gamepad bits. Guide and Misc1 are deliberately ignored. Both triggers run through 256 opposing values. Windows builds additionally compare the numeric masks with the SDK constants at compile time.

On Apple arm64 with Apple Clang 21, CMake 3.31.6 and SDL 3.2.28, the Mac fixture reproduced [the Windows virtual CSV](evidence/virtual.csv) byte for byte. Twelve connected samples and one detach produced six edges and four pause requests. This measures the original low-level Mapper. Select first produces Mission before Pause. Same-sample Start and Select produce Pause only.

[Archived replay](../../Native/input/replay_tests.cpp) passed all 486 samples. Both idle recordings (168 XInput and 305 SDL) stayed quiet through the controller session. The lower-level mapper matched movement and look within .0003 for the four-decimal CSVs and matched action masks, readiness and pause flags exactly. Only the virtual run has a known fixed time step. Idle look stayed inside the deadzone throughout the other two traces.

The [automatic drivers](CONTROLLER_SESSION.md#driver-entry-point) exercise sparse XInput discovery and SDL virtual attachment, selection and reconnection. The [recovery recorder](MONITOR.md#integrated-host-recovery) compared all 246 SDL samples with a separate synthetic XInput driver moving from slot 3 to slot 0 after disconnect. The two sessions agreed on button snapshots, selection timing, pause, menu, simulation ticks and actions.

The [controller host](CONTROLLER_SESSION.md#integrated-host-entry-point) exercised 36 interruption orders, synthetic XInput polling and SDL virtual selection and removal. The [nine-trial review](EVE_CHECKLIST.md) used synthetic observations only. The two-pad virtual shortcut recorded 250 samples and one session Pause. It was rejected as live evidence. The [profile tests](CONTROLLER_PROFILES.md) cover bindings, storage recovery and the pause menu. The [stick checks](MONITOR.md#independent-stick-trials) use synthetic recordings. The extra SDL targets exercise the virtual device and shortcut recording. The default suite includes the [compiled ledger check](../../Native/input/route_tests.cpp) through synthetic XInput fields, inventory parser, five-trial review and trigger sweep. In the SDL builds every ledger row also runs through a virtual gamepad. The virtual monitor separately exercises short button taps delivered between snapshots and the digital drift recovery menu. Python is required to include all the checks. The [session notes](CONTROLLER_SESSION.md) cover remapping, tuning and pause recovery.

The [shortcut tests](../../Native/input/test_recording.py) now run all eight trial patterns through two local virtual pads. Every 250-row recording passed the fixture checks and failed the live source check. The session produced Mission on standalone release, one Pause for each Start trial, independent trigger edges and clockwise movement and look sweeps. No synthetic keyboard observation was needed for the fixture checks.

A second session picked synthetic XInput slot 3 while the SDL fixture selected its second virtual pad. All 2,000 recorded samples across eight patterns agreed on digital state, pressed and held actions, pause requests, menu and wheel state, movement and camera motion within .0003, and triggers within .0021. Comparison runs before CSV publication. A trial with a nominal .40 trigger release stopped at sample 140. XInput retained the action at 102/255 while the SDL fixture had already fallen below .40. Both values printed as .4000 in the old format.

The paired trigger sweep now takes 24 steps per ramp to avoid sampling exactly on .40 or .55. A separate [adapter test](../../Native/input/tests.cpp) checks each threshold and the next lower value on both channels. The first active press codes were 141 and 18022, and the lowest held codes were 102 and 13107 for synthetic XInput and SDL respectively.

The optional [button sweep](MONITOR.md#optional-button-sweep) covered the twelve digital positions outside Select and Start. Synthetic XInput and virtual SDL agreed on all 1,000 samples including centered wheel cancellation. The separate reviewer requires a completed `buttons.csv` and both routing and keyboard observations for live review.

The selected SDL driver recovered a quick LT squeeze and an RT hold at half travel. The recorder rejected hidden trigger transitions. During recovery the raw stick and LT channels remained visible while the host returned no gameplay frame. The [joint review](MONITOR.md#reviewing-the-complete-set) exercised 18 synthetic observations and rejected two sets from the same backend. Driver tests also exercised short Cancel versus Confirm, both Walk and Crouch toggles through the menu, and changing between attached controllers while paused.

One [series](MONITOR.md#eight-trials-in-one-launch) also ran all eight patterns in one process. The test compared the generated sheet with the staged template, verified that both observation fields stayed unobserved and checked all 2,000 samples. The same SDL instance was picked eight times. Both the single recording and the series exercised near-boundary drift on the simultaneous press. The original stdout archive remained unchanged.

A separate disposable harness compiled copies of the Windows series and recovery loops on Mac with deterministic 16–63 ms simulated intervals, injected XInput fields and two virtual SDL controllers. A local reviewer copy recognizing only the simulation labels for those two backends checked 1,558 samples on each. The production reviewer rejected all 18 files. Holding still through the fourth pick timeout kept the first three recordings and left the fourth partial on both backends. This experiment used synthetic observations and is separate from CTest.

The [timing test](../../Native/input/test_timing.py) now runs the same [polling loops](../../Native/input/monitor_recording.hpp) as the Windows shortcut in CTest. It injects a clock and slot reader and uses two local virtual SDL pads. At simulated 16–63 ms intervals the eight gestures and recovery produced 1,552 samples per backend, with 1.938 seconds of sampled overlap during recovery. The live checks rejected all 18 fixture files. Both runs also left only partial files for the ten-second pick timeout, mirrored recovery input and 60-second recovery timeout. Each simulated recovery starts with a fresh SDL lifetime, as it would in a separate launch.

The [retry tests](../../Native/input/test_retry.py) simulated an early pair and a timed-out fourth pick. The planner retained two validated rows and requested six fresh observations of each kind. The joint reviewer accepted the replacement set after all synthetic entries were filled. A separate virtual launch repeated rows 3, 5 and 8 and preserved the original files byte for byte. A wrong backend, altered observation, missing retained run or reused retry path stopped the launch. The native timing fixture also read two Python-generated plans unchanged. It wrote the five requested synthetic slot recordings and two virtual SDL recordings into separate test folders. All seven were refused as live evidence.

The timing fixture checked that SDL reported all eight hardware hints disabled on Mac. A CMake 3.31.6 configuration with both required and disabled Python discovery failed as intended. The [Windows offline preflight](MONITOR.md#repeat-offline) uses the required flag and keeps live hardware polling separate.

### Windows x64 cross-build on Mac

[The cross-check](../../Native/input/cross_windows.py) compiled and linked ten default targets and twelve with SDL, including the monitor and timing fixture. CMake 3.31.6, LLVM-MinGW Clang 23.1.7 and the Windows SDL 3.2.28 VC SDK, Release with warnings as errors. The first syntax check exposed five errors from the Windows `near` macro and one two-argument GDI+ Save call. Renaming the local variable and passing a null encoder settings pointer resolved both.

The Mac `llvm-readobj` tool identified all 22 files as COFF x86-64. Only the monitor directly imported `XInputGetState`. It also imported SDL gamepad enumeration, button and axis readers. No direct import matched the script's short list of desktop output functions. The copied x64 SDL DLL matched the VC SDK byte for byte. Four changes to a copy of the import listing caused the checker to reject a missing reader, SendInput, an incorrect architecture and a test importing the live slot reader.

## Not verified

Mac tests exercise XInput field decoding with a synthetic struct. They cannot call Windows XInput, validate the Microsoft SDK check under MSVC, establish the physical pad model, or observe Steam routing or keyboard visibility. The CSV detach row uses a closed handle. The separate [session assertions](CONTROLLER_SESSION.md) also detach the virtual joystick while its gamepad handle is open. Hardware removal remains unverified.

The cross-build used MinGW headers and import libraries. Its monitor references XINPUT1_3.dll, libc++.dll and libunwind.dll. Do not deploy these files. No Windows target was executed here. A direct import check cannot establish behavior inside SDL, Steam or dynamically loaded code. See the separate [live test card](MONITOR.md).

## Assumptions

Run from the lane root with CMake and CTest on PATH. Python 3.9+ enables offline layout, recording, inventory and trial tests. The SDL run uses the official [SDL 3.2.28 release](https://github.com/libsdl-org/SDL/releases/tag/release-3.2.28) for macOS. Place the unmodified `SDL3.xcframework`, `share` and `LICENSE.txt` from the DMG together in the ignored SDK directory below. Keep dependencies local. See [Mac status](../../AGENT_COMMS/lanes/controls-status-mac.md) for the checksum and license.

```sh
cd Native/input
warnings="-Wall -Wextra -Wpedantic -Werror"
cmake -S . -B build/mac/default -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS=$warnings"
cmake --build build/mac/default
ctest --test-dir build/mac/default --output-on-failure
cmake -S . -B build/mac/sdl -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS=$warnings" -DPREY_INPUT_SDL=ON \
  -DSDL3_DIR="$PWD/build/mac/sdk/share/cmake/SDL3"
cmake --build build/mac/sdl
ctest --test-dir build/mac/sdl --output-on-failure
build/mac/sdl/pad_monitor --virtual > build/mac/current.csv
diff -u ../../Docs/controls/evidence/virtual.csv build/mac/current.csv
python3 summarize_capture.py build/mac/current.csv
build/mac/sdl/pad_monitor --virtual --record build/mac pick
build/mac/sdl/pad_monitor --virtual --record build/mac pick right
series_parent=$(mktemp -d build/mac/series.XXXXXX)
build/mac/sdl/pad_monitor --virtual --series "$series_parent/trials"
build/mac/sdl/pad_monitor --virtual --recover build/mac
build/mac/sdl/pad_monitor --virtual --buttons build/mac
cmake -S . -B build/mac/sanitized -DCMAKE_BUILD_TYPE=Debug -DPREY_INPUT_SDL=ON \
  "-DSDL3_DIR=$PWD/build/mac/sdk/share/cmake/SDL3" \
  "-DCMAKE_CXX_FLAGS=$warnings -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
cmake --build build/mac/sanitized
ctest --test-dir build/mac/sanitized --output-on-failure
```

The CSV comparison is a diagnostic for this SDK and fixture. Review differences in precision and line endings before treating a mismatch as a changed input.

The optional last argument after `pick` in virtual mode is one of the first eight [trial names](../../staged/controls/steam/trials.csv). It defaults to `select-first`. For the separate recovery row use `--virtual --recover` as shown above. Live recordings never accept a scripted pattern. All scripted recordings retain the `SDL_virtual` label. The live reviewer has no command-line override for virtual sources.

### Repeat the Windows link check without running Windows code

From `Native/input` on Mac with CMake 3.22+ and Python 3.9+ on PATH, supply the two unpacked directories. Use the Mac universal LLVM-MinGW toolchain and the **Windows VC** SDL SDK here. Keep them under ignored build storage along with their notices. The script makes a new `build/mac/cross-*` folder, runs the Mac compiler and linker and reads the import tables. Never run CTest in these cross-build directories. The separate [MSVC preflight](MONITOR.md#repeat-offline) stays on EVE.

```sh
python3 cross_windows.py build/mac/cross-tools/llvm-mingw build/mac/cross-tools/SDL3-3.2.28
```

| Local dependency | Verified archive SHA-256 | License notes |
| --- | --- | --- |
| [LLVM-MinGW 20261202 UCRT macOS universal](https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/llvm-mingw-20261202-ucrt-macos-universal.tar.xz) | `cbf33e0d169989c45f250c01e22f6db85471def1c53474a9b408419de2f2e4fa` | LLVM Apache 2.0 with LLVM exceptions, ISC wrapper, individual MinGW-w64 notices including public domain and LGPL 2.1 or later for xinput.h |
| [SDL 3.2.28 VC SDK](https://github.com/libsdl-org/SDL/releases/download/release-3.2.28/SDL3-devel-3.2.28-VC.zip) | `dc8328a923643a19a53e54ca418e8e2ac49f3cf6c95e90bbebf758cd3a00c2fb` | zlib, LICENSE.txt retained |
