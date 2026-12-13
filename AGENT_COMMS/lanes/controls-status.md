# Controls lane · 13 December 2026

## Verified

- Started on `lane/controls` at `612a487`. Read the five handoff documents. Initial gaming check returned `NOT_GAMING`.
- Read-only inspection matched the installed EXE to the documented build and both config hashes to the manifest. Counted 37 bindings. Native currently previews models with keyboard controls.
- Built [standalone input](../../Native/input) and wrote [input and QoL plan with Clint's future test card](../../Docs/controls/INPUT_PLAN.md). The first MSVC compile hit the Windows `near` macro. Renamed the test helper and reran. SDL3 wasn't discoverable locally. Verified the [official VC 3.2.28 SDK](https://github.com/libsdl-org/SDL/releases/tag/release-3.2.28) ZIP against GitHub's SHA-256 `dc8328a923643a19a53e54ca418e8e2ac49f3cf6c95e90bbebf758cd3a00c2fb` and expanded only under ignored `Native/input/build/sdk`. No global installation.
- Windows x64 Release, MSVC 19.44, CMake 4.4.4. Final default build passed CTest 1/1. Gaming check then reported GAMING, so skipped the next build until NOT_GAMING. Final SDL-enabled build passed 1/1. Both include synthetic controller mapping, focus/disconnect suppression, menu navigation and timing. The second also compares both adapters.
- Local input commit `eecfdee`. Added the [packaging plan](../../Docs/controls/PACKAGING_PLAN.md), [shared proposals](controls-proposals.md) and [staged draft with apply and rollback notes](../../staged/controls/README.md). Verified JSON format against the upstream schema and checked the launch argument list and file-presence check against the plan. Schema copy and SDK remain local in ignored build output.

Reproduce from the lane root only when the gaming check reports NOT_GAMING before each build. Use the SDK path above or substitute an approved local VC SDK. The PATH edit is process-local.

```powershell
cmake -S Native/input -B Native/input/build -G "Visual Studio 17 2022" -A x64
cmake --build Native/input/build --config Release --target input_tests
ctest --test-dir Native/input/build -C Release -R '^synthetic_input$' --output-on-failure

$sdk = (Resolve-Path 'Native/input/build/sdk/SDL3-3.2.28').Path
$env:PATH = "$sdk\lib\x64;$env:PATH"
cmake -S Native/input -B Native/input/build/sdl -G "Visual Studio 17 2022" -A x64 -DPREY_INPUT_SDL=ON "-DSDL3_DIR=$sdk\cmake"
cmake --build Native/input/build/sdl --config Release --target input_tests
ctest --test-dir Native/input/build/sdl -C Release -R '^synthetic_input$' --output-on-failure
```

### Follow-up · 13 December, 17:27 Central captures

- Reread the main-tree permissions and checked the gaming lock before building and running. [Import review](../../Docs/controls/ORIGINAL_INPUT.md) found DINPUT!DirectInputCreateA and USER32 key/message functions. Chose controller-only Steam Gamepad with no legacy proxy or key translation.
- [Standalone native monitor](../../Docs/controls/MONITOR.md) built Release x64. Fixed a test assumption about desktop rearming after detach. CTest passed 2/2. Live XInput and SDL each saw two endpoints. One selected device per run supplied 168 and 305 samples respectively. Small axis variations produced no movement. A separate SDL virtual controller exercised both triggers and three Select/Start combinations. PNG and CSV evidence is linked in the monitor card. No test windows or background monitor remained.
- [Staged Steam template](../../staged/controls/steam/README.md) covers seven gamepad groups. The mapping ledger matched all 37 legacy inputs in order. The offline check rejected keyboard, mouse and Show Keyboard mutations. No Steam files changed.

## Not verified

Deliberate live pad actions, Steam routing, keyboard suppression, gameplay pause, save and subtitle behavior remain untested. No game, viewer, focus experiment or asset test launched. No remaster executable, live listing or restore tested. No fix claimed.

## Assumptions

Keep Phase 1 unchanged. The next test needs the lead to apply the staged per-game layout to an isolated shortcut after Clint approves. Check both Select/Start orders and simultaneous input with the [monitor card](../../Docs/controls/MONITOR.md). No staged file has been applied.
