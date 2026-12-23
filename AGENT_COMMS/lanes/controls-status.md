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

### Overnight Windows review · 13 December

- Started clean and level with main at `b942209`. No merge needed. No filled live sheets at the two checklist paths. Skipped physical collection and left Steam and the game unchanged.
- Ran the two-sheet reviewer on synthetic fixtures. All 18 matched. The suite's 54 adverse observations blocked review before any success output. The original config and stock layout matched all 37 inputs and seven gamepad groups. The staged VDF showed 16 regular bindings, separate Start and Select and zero flagged command strings. The read-only inventory found only Enter and Mouse1 shared the same quoted fields and output. Mouse2 retained its additional field.
- MSVC's first build lacked the declaration of std::to_string in consumers of the profile store. Added the standard string header there. No tests changed. Release CTest passed 19/19 default and 22/22 SDL under ignored `Native/input/build/eve-default` and `eve-sdl`. Checked the gaming lock before each CTest invocation. Reran timing and shortcut recording with a build-local guard that also recognizes child executables named in Windows command lines.
- Added [offline replay](../../Native/input/replay_trials.py) for the native timing fixture. [Diagnostic results](../../Docs/controls/evidence/windows-offline.md) came from `Native/input/build/eve-sdl/timed recordings ktmumk2b`. Checks rejected reused folders, reversed order, a missing set, a live-labelled input and a stopped recovery with no success output. No live controller test, game launch, desktop capture or Unity run.
- After `b26615c`, checked the recovery watcher with real-time writes to synthetic partials on Windows. One cue per valid backend, zero cues on either simulated popup correction. This used a Python writer with the file open. The physical series and Steam checks remain deferred.

### Overnight host dispatch follow-up

- Started on `lane/controls` two commits ahead of main and zero behind. The [offline replay](../../Docs/controls/evidence/windows-offline.md) passed 18/18 again. Reran the SDL build's synthetic `controller_trials` test. No physical collection or layout change.
- Added [host route verification](../../Docs/controls/CONTROLLER_SESSION.md#windows-host-dispatch). The new `host_routes` CTest passed in each MSVC x64 Release build. The default and SDL builds produced three traces across synthetic XInput and virtual SDL. All 63 observed route outputs matched the expected 21 per trace. The comparison rejected four deliberately invalid inputs. [Diagnostic table](../../Docs/controls/evidence/host-routes.md). The previous full-suite totals predate this new target.

### Overnight restart and interruption follow-up

- Started three commits ahead of main and zero behind. Reran the 18 offline timing trials and the SDL build's synthetic joint reviewer. Both passed without physical presses. The original config retained its reviewed hash.
- Added a shared read-only startup path for the driver menu and its initial profile. Checked five targeted CTests in each Release build and the [profile diagnostic](../../Docs/controls/evidence/profile-restart.md) in fresh processes. Each source kept the same first generation and left the incomplete second generation untouched. No live Steam observation or visual capture.
- Final process logs are under ignored `Native/input/build/eve-default/remap-15eb0e21f816406dbb6c5558fd4339d3/diagnostic.txt` and `Native/input/build/eve-sdl/remap-ce569afcf8254bdc853e48008f58d9e8/diagnostic.txt`.

### Overnight profile migration follow-up

- Started four commits ahead of main and zero behind. Reran [18 offline trials](../../Docs/controls/evidence/windows-offline.md) and the SDL build's synthetic reviewer without physical input. All passed. Select+Start produced one Pause in each simulated order. Steam and controller mode stayed untouched.
- Exposed the verified startup format. The [migration diagnostic](../../Docs/controls/evidence/profile-migration.md) passed six cross-backend migrations and six fresh reloads. Recovery skipped three unusable generations and preserved their contents. With no valid generation the loader required an explicit choice of defaults to continue.
- Passed `profile_storage`, `controls_menu` and `host_routes` in both MSVC Release builds. Local diagnostic log in ignored `Native/input/build/eve-sdl/migration-70v2px_s/diagnostic.txt`. The legacy profiles were generated fixtures. No game or Steam capture.

### Overnight save conflict follow-up

- Started five commits ahead of main and zero behind. All 18 simulated trials passed from the existing recordings. The offline observer, pair and layout tests passed. The staged VDF kept separate regular Select and Start assignments across seven controller-only sources. No physical presses or Steam changes.
- Added [save conflict protection and diagnostics](../../Docs/controls/evidence/profile-conflicts.md). A stale Apply preserved the draft and active settings. Two threads starting from generation 14 produced one generation 15 and one conflict. A reviewed rollback preserved 15 and published 16. Keep one writing process.
- Both Release builds passed `profile_conflicts`, `profile_storage`, `controls_menu`, `host_routes`, `controller_host` and `controller_drivers`. The SDL migration replay passed all six round trips. Logs under ignored `Native/input/build/` are `eve-default/conflicts-38cd0573a64340fd9dc061ae45734ff4.txt`, `eve-sdl/conflicts-4e1560fdbbac46b59dddd112ad22392a.txt` and `eve-sdl/migration-ts4nn1im/diagnostic.txt`.

### Overnight recovery prompt follow-up

- Started six commits ahead of main and zero behind. All 18 simulated trials passed from existing recordings. The synthetic joint reviewer passed. The staged Steam layout retained separate regular Select and Start assignments. No physical input or Steam changes.
- Added [controller recovery](../../Docs/controls/evidence/recovery-prompt.md). A new save during review required a fresh choice. The default and SDL Release builds each passed seven targeted tests covering recovery, conflicts, menu, storage, host routes, host and drivers. Both backends recovered without publishing. All six migration round trips passed.
- Offline logs under ignored `Native/input/build/` are `eve-sdl/replay-715a127c430141a99a639eb43a1db4f7.md`, `eve-default/recovery-ab48ba4f23c940aaad06621c853601b0.txt`, `eve-sdl/recovery-f6ac15e9ff884e7fad39601670eb79cb.txt` and `eve-sdl/migration-cmw6qbsi/diagnostic.txt`. No visual capture.

### Overnight drift recovery follow-up

- Regenerated the recordings with the rebuilt timing fixture. All 18 corresponding CSV hashes matched the archived set and the replay summaries agreed. Fresh local report in `Native/input/build/eve-sdl/drift-replay-666446d3961748938d62ec4434832296/diagnostic.md`.
- Started seven commits ahead of main and zero behind. All 18 simulated timing trials and the synthetic joint reviewer passed without physical presses. The staged VDF retained separate Select and Start assignments. No Steam or controller mode change.
- Added [physical release hints and a drift diagnostic](../../Docs/controls/evidence/recovery-drift.md). Both drivers allowed D-pad recovery under drift and rejected interrupted Confirm. After recovery each physical stick and trigger independently blocked Resume. All targeted checks passed, 16 in the default Release build and 17 in SDL including drift. Six migration round trips passed.
- Diagnostic logs under ignored `Native/input/build/` are `eve-sdl/replay-39e8a3b0164b421e846751e121b92560.md`, `eve-default/drift-22698c402d84488fa4534c514a7db11f.txt`, `eve-sdl/drift-1f9fdebf7f16405883fb23f5207736e9.txt`, `eve-default/regression-c07a671522114ac7bae2507fdf8b2d1d.txt`, `eve-sdl/regression-53bd573637234ad98860784f8f9b308a.txt` and `eve-sdl/migration-8hwz9sc2/diagnostic.txt`. No visual capture.

### Overnight idle calibration follow-up

- Started eight commits ahead of main and zero behind. The [offline reviewer](../../Docs/controls/evidence/windows-offline.md) passed on archived and newly generated fixtures. All 18 CSV hashes matched. The staged Select and Start assignments stayed separate. No physical presses, Steam changes or game launch.
- Added the [optional idle check](../../Docs/controls/evidence/idle-calibration.md) to Test. Both drivers suggested the same values without editing settings. Tested 187 boundaries and noise at four rates. All 18 targeted default and 19 targeted SDL checks passed. Windows output names matched the revised cross-build inventory. The macOS build remains unverified this turn.
- Local diagnostics under ignored `Native/input/build/` include `eve-sdl/calibration-replay-9c7d897426aa4319b0800655bb5c413b/diagnostic.md`, `eve-sdl/idle_calibration-7b7d86d1e6a443b08a9c939166679aa1.txt`, `eve-sdl/recovery_drift-35f07ef7aec740e08efbd0e08b9954f3.txt`, `eve-default/idle_calibration-04b56e58e24d483b8c872182c917df03.txt` and `eve-default/recovery_drift-07e80e10c9c54598a4d2c5a7aec80c3c.txt`.

### Overnight calibration preview follow-up

- Started nine commits ahead of main and zero behind. Both offline timing reviews passed 18/18. Fresh and archived CSV hashes matched. The staged controller layout retained separate Select and Start assignments. No physical input, Steam or game changes.
- Added [explicit preview and grouped Undo](../../Docs/controls/evidence/calibration-preview.md). Verified 32 combinations, interruption, discard, Apply, both cross-backend restarts and six legacy migrations. All 18 targeted default and 19 targeted SDL checks passed. The monitor and tests used simulated inputs only.
- Local captures under ignored `Native/input/build/eve-sdl/` include `preview-replay-5042fdac97024da0bffc98e195677b10/diagnostic.md`, `migration-i02w9or7/diagnostic.txt`, `idle_calibration-1a2ddb0257b34f06ab14b377eec8fc90.txt` and `recovery_drift-f09bb7cd48a34cc98eec1293b3416267.txt`. No visual capture.

### Overnight calibration handoff follow-up

- Started ten commits ahead of main and zero behind. Both archived and new offline reviews passed 18/18 with matching CSV hashes. The staged layout kept Select and Start separate. No physical input, Steam change or game launch.
- Added [same-session backend switching](../../Docs/controls/evidence/calibration-handoff.md) to ControllerHost. Both directions passed interrupted selection, preview loss, Apply, reconnect, blocked input, conflict and recovery checks. The earlier 32 calibration combinations concerned preview and discard. Apply and reload were separate tests. All 18 targeted default and 20 targeted SDL checks passed.
- Local diagnostic captures under ignored `Native/input/build/` include `eve-sdl/handoff-replay-c1df1dfe49c84ba38c9dac0db9372404/diagnostic.md`, `eve-sdl/calibration_handoff-7de6edcaeeb64373930ae72b31ab9e0c.txt`, `eve-sdl/handoff-regression-46194600de38419995f8953a1233254d.txt` and `eve-default/handoff-regression-534c78b689e743c0829e2bd60dd52fef.txt`.

### Overnight controller selection follow-up

- Started eleven commits ahead of main and zero behind. The archived and fresh offline reviews passed 18/18 each with matching CSV hashes. The staged controller layout retained separate Select and Start outputs. No physical presses, Steam changes or game launches.
- Reproduced two [SDL selection failures](../../Docs/controls/evidence/controller-discovery.md). The direct host missed a second pad's tap between samples and ignored held Guide on another pad. Both candidate orders now reject those gestures and accept an isolated retry while paused. The virtual remap test followed the actual Guide binding. All 24 default and 26 targeted SDL checks passed.
- Local diagnostic captures under ignored `Native/input/build/` include `eve-sdl/discovery-replay-08fe624a07cf4b11a2eed0a01feb6e9c/diagnostic.md`, `eve-sdl/discovery-regression-2668730a517e49d799a6ab04885297db.txt` and `eve-default/discovery-regression-06aa0564ca394cd889c2bd237572954f.txt`. No visual capture.

### Overnight desktop input follow-up

- Started twelve commits ahead of main and zero behind. Both archived and fresh offline reviews passed 18/18 with matching CSV hashes. Select+Start yielded one Pause on both simulated backends in all three orders. The staged bindings remain separate. No physical input, Steam changes or game launches.
- Added a [separate desktop session and SDL window adapter](../../Docs/controls/evidence/desktop-input.md). Synthetic tests covered relative motion across four update rates, short presses, shared keys, toggle settings, pause and rejection of gamepad events. All 24 default and 26 targeted SDL checks passed.
- Diagnostic logs under ignored `Native/input/build/` include `eve-sdl/desktop-replay-e6c9977329134261bfb4417bbc0bf5fb/diagnostic.md`, `eve-sdl/desktop-regression-af7dd126bf4343fa952eb8c0ffd170e1.txt` and `eve-default/desktop-regression-8c2fd0b0c5ac4a169404a9cb1a88f741.txt`. No visual capture.

### Overnight paired replay follow-up

- Started thirteen commits ahead of main and zero behind. The archived and fresh offline sets both passed 18/18, with matching CSV hashes. No physical input, Steam edit or game launch.
- Added [sample comparisons across backends](../../Docs/controls/evidence/paired-replay.md). All 1,552 sample pairs matched, including one Pause for each Select+Start order. Nine altered cases were rejected. Both native timing tests and 12 targeted regression checks passed. The staged layout retained separate Start and Select assignments.
- Local diagnostic captures under ignored `Native/input/build/eve-sdl/` include `timed recordings xds5pacp/diagnostic.md`, `timing-review-12b6bb99af7549aeb2a1084530f27feb.txt` and `paired-regression-36e69a74d7794f51b77cfeade045f714.txt`. No visual capture.

### Overnight XInput slot read follow-up

- Started fourteen commits ahead of main and zero behind. Both offline reviews passed 18/18 with 1,552 paired samples and matching CSV hashes. No physical input, Steam changes or game launch.
- [XInput discovery](../../Docs/controls/evidence/xinput-slot-errors.md) now discards an incomplete scan and reports the failed slot. Both Release builds passed 48 synthetic error cases. All 24 default and 26 targeted SDL checks passed, plus two timing tests and seven virtual recording tests run with individual launch checks.
- Diagnostic captures under ignored `Native/input/build/eve-sdl/` include `timed recordings 0ph8oygj/diagnostic.md`, `controller_drivers-948bb57e030041c58efd336dc2c2f220.txt`, `slot-timing-886a416ab1174dd7a42fb5883bee97c4.txt` and `slot-recording-f851bbf6d18b4621a0e7285a51322c61.txt`. No visual capture.

### Overnight paused menu follow-up

- Started fifteen commits ahead of main and zero behind. Both offline reviews passed 18/18 with 1,552 matching sample pairs and unchanged CSV hashes. No physical input, Steam edit or game launch.
- Reproduced and corrected [Guide overlap on Resume and reserved taps during calibration](../../Docs/controls/evidence/paused-menu.md). Twelve combinations preserved the settings draft until a separate Apply. Both builds passed their targeted checks, plus two timing and seven virtual recording tests.
- Local diagnostic captures under ignored `Native/input/build/eve-sdl/` include `timed recordings _t8w0k8y/diagnostic.md`, `controller_host-e1d2577007514944a88e97abab0aa49b.txt` and `menu-regression-136dd2b47b214c52af11d6e8ac0f5c40.txt`. No visual capture.

### Overnight newer settings recovery follow-up

- Started sixteen commits ahead of main and zero behind. Archived and fresh offline reviews each passed all 18 trials and 1,552 sample pairs. All 18 CSV hashes matched. No physical input, Steam edit or game launch.
- Reproduced two [newer profile recovery failures](../../Docs/controls/evidence/newer-profile.md). Recognized newer files now prevent publication and invalidate stale choices. Repeated Apply preserved the paused draft. Both builds passed their targeted checks and six older-format migrations passed across backends.
- Local diagnostic captures under ignored `Native/input/build/eve-sdl/` include `upgrade-replay-b893747afa1e4c7db760fa7879ca8325/diagnostic.md`, `migration-kozeyf1q/diagnostic.txt` and `upgrade-regression-74e50a1857f74e5e870a508c3968c14e.txt`. No visual capture.

### Overnight series marker follow-up

- Started seventeen commits ahead of main and zero behind. Archived and rebuilt offline runs each passed 18/18 with 1,552 matching sample pairs. All 18 CSV hashes matched. No physical input, Steam edit or game launch.
- Reproduced four false accepts with synthetic files. [Series marker checks](../../Docs/controls/evidence/series-markers.md) now cover the observer review, pre-recovery check, retry planning and native retry startup. Eight targeted CTest suites, two timing tests and seven virtual recording tests passed.
- Local diagnostics under ignored `Native/input/build/eve-sdl/` include `timed recordings e46ivykt/diagnostic.md`, `marker-regression-99f498c06e494ac7add8729f1b20c939.txt`, `marker-timing-a9d0f0c66c294e6fa6a15bb75470db23.txt` and `marker-recording-562843f3c0ad40daaebdb657988626f4.txt`. No visual capture.

### Overnight isolated confirmation follow-up

- Started eighteen commits ahead of main and zero behind. Archived and rebuilt reviews passed 18/18 with 1,552 paired samples and unchanged CSV hashes. No physical input, Steam edit or game launch.
- Reproduced [unintended Apply and interrupted idle sampling](../../Docs/controls/evidence/isolated-confirm.md). All 20 mixed-button cases left the test directory empty until a separate Apply. Passed 24 default and 26 SDL CTest cases, two timing tests and seven virtual recording tests.
- Local diagnostics under ignored `Native/input/build/eve-sdl/` include `timed recordings 0fonpzd6/diagnostic.md`, `digital-before-6182a3c55e22433395fb9951582051f0.txt` and `digital-after-81b5820a91c34b5693525d87ddefefba.txt`. No visual capture.

### Overnight fractional deadzone follow-up

- Started nineteen commits ahead of main and zero behind. Archived and rebuilt offline reviews each passed 18/18 with 1,552 matching sample pairs and unchanged CSV hashes. No physical input, Steam edit or game launch.
- Reproduced three [fractional deadzone failures](../../Docs/controls/evidence/fractional-deadzones.md). The editor and calibration now use the same steps. Both backend directions saved and reloaded 32% and 21% while retaining the original profile. Passed 24 default and 26 SDL checks, two timing tests and seven virtual recording tests.
- Local diagnostic captures under ignored `Native/input/build/eve-sdl/` include `timed recordings fao0091s/diagnostic.md`, `fractional-before-b1671ef6d3614149b884dfffee2bcd99.txt` and `fractional-after-7f07b3374c00402baccde7f9012da937.txt`. No visual capture.

### Overnight local package follow-up

- Started twenty commits ahead of main and zero behind. The offline reviewer passed all 18 archived trials and 1,552 sample pairs. Separate Select and Start assignments matched the staged layout. No physical input, Steam edit or game launch.
- Added a [read-only local package check](../../Docs/controls/evidence/launcher-package.md) and tested both proposed package shapes in memory. Six package tests passed. Six targeted CTest cases passed in each Release configuration. No private package was created or extracted.
- Local diagnostic logs under ignored `Native/input/build/eve-sdl/` include `package-9fe00319a59d48df93fbb5c4671e0984.txt` and `replay-9c589b4345874cda869a121952ac3102.md`. No visual capture.

### Overnight original desktop input follow-up

- Started 21 commits ahead of main and zero behind. Both offline reviews passed 18/18 and 1,552 sample pairs. All 18 CSV hashes matched. No physical input, Steam edit or game launch.
- Added 21 missing desktop positions. The [compiled comparison](../../Docs/controls/evidence/original-keys.md) matched all 37 input rows on both desktop paths and both simulated controller backends. Passed 25 default and 27 SDL CTest cases, two timing tests and seven virtual recording tests.
- Local diagnostics under ignored `Native/input/build/eve-sdl/` include `timed recordings e96v30p3/diagnostic.md`, `original-keys-883a92998a894c5abeecd715b52cdeff.txt` and `original-keys-recording-95e4a7053fcd49209eee84e8297143a3.txt`. No visual capture.

### Overnight binding preview follow-up

- Started 22 commits ahead of main and zero behind. Archived and rebuilt reviews each passed 18 trials and 1,552 paired samples. All 18 CSV hashes matched. No physical input, Steam edit or game launch.
- Reproduced a false Swap offer and added [binding previews](../../Docs/controls/evidence/binding-preview.md). All 666 changes matched their previews and Undo restored the bindings. Virtual SDL kept a swap pending across Select+Start with Confirm held. Passed 25 default and 27 SDL CTest cases plus two timing and seven virtual recording tests.
- Local diagnostics under ignored `Native/input/build/eve-sdl/` include `timed recordings fosz0yjd/diagnostic.md` and `binding-preview-after-4ece88a3c035468f9efb6d114054261e.txt`. No visual capture.

### Overnight controller prompt follow-up

- Started 23 commits ahead of main and zero behind. Archived offline review passed 18 trials and 1,552 paired samples. No physical input, Steam edit or game launch.
- Added [gameplay prompt data](../../Docs/controls/evidence/controller-prompts.md). Synthetic XInput and virtual SDL each followed 74 default and remapped prompts. Profile tests covered 372 legal binding choices. Passed 12 targeted default and 14 targeted SDL checks.
- Local diagnostic captures under ignored `Native/input/build/` include `eve-default/controller-prompts-b25b44f395ed4a9fba0a6717f0a6bac0.txt`, `eve-sdl/controller-prompts-70fc517aee594bafa5213e0f25485c17.txt` and `eve-sdl/replay-46d9c231a9724e01a399ddc8fe6cd5ea.md`. No visual capture.

### Overnight menu navigation follow-up

- Started 24 commits ahead of main and zero behind. The archived and fresh offline reviews each passed 18 trials and 1,552 sample pairs. All 18 CSV hashes matched. No physical input, Steam edits or game launch.
- [Menu navigation evidence](../../Docs/controls/evidence/menu-navigation.md) records 27 repeats in three seconds at all seven tested rates and zero extra stick-noise events. Both paused hosts waited for neutral after Select+Start. Passed 25 default and 27 SDL CTest checks plus nine SDL timing and recording tests.
- Diagnostic logs include `Native/input/build/eve-sdl/timed recordings qc0ohok5/diagnostic.md` and `Native/input/build/eve-sdl/menu-navigation-after-be4ec05b18264081bc188bd7043ea112.txt`. No visual capture.

### Overnight radial selection follow-up

- Started 25 commits ahead of main and zero behind. The offline reviewer passed 18 trials and 1,552 sample pairs on archived and fresh data. Staged gamepad scan found separate Select and Start outputs. No physical input, Steam edits or game launch.
- [Wheel boundary diagnostic](../../Docs/controls/evidence/wheel-edges.md) reproduced 120 wrong releases per backend under deliberate one-degree wobble. With a three-degree margin each backend recorded zero wrong releases and previews. Passed 25 default and 27 SDL CTest cases plus nine timing and recording tests.
- Local captures include `Native/input/build/eve-sdl/timed recordings o72liyei/diagnostic.md` and `Native/input/build/eve-sdl/wheel-edges-after-ce57f0d8efd44d98b092caf62b96bcd6.txt`. No visual capture.

### Overnight recording integrity follow-up

- Started 26 commits ahead of main and zero behind. Archived and fresh offline reviews each passed 18 trials and 1,552 paired samples. All 18 CSV hashes matched. No physical input, Steam edits or game launch.
- [Recording integrity diagnostic](../../Docs/controls/evidence/capture-integrity.md) covers 12 previously accepted conflicts and six button-sweep diagnostics. The reviewers now reject all 18 conflicts. Retry planning and native retry startup also reject mixed folders. Passed 10 default and 11 SDL CTest checks plus nine timing and virtual recording tests.
- Local diagnostics include `Native/input/build/eve-sdl/timed recordings ytu2rler/diagnostic.md` and `Native/input/build/eve-sdl/capture-integrity-recording-7a2a02a03c6a439ea4eba7f467d99907.txt`. No visual capture.

### Overnight idle calibration follow-up

- Started 27 commits ahead of main and zero behind. Archived and fresh offline reviews passed 18 trials and 1,552 sample pairs each. All CSV hashes matched. No hardware input, Steam edits or game launch.
- [Idle calibration diagnostic](../../Docs/controls/evidence/idle-events.md) reproduced missed peaks. The SDL host now includes all six axes between polls without adding drift time. Short Select+Start interrupted calibration. Passed 25 default and 27 SDL CTest cases plus nine timing and recording tests.
- Local diagnostics include `Native/input/build/eve-sdl/timed recordings 1jr9j297/diagnostic.md` and `Native/input/build/eve-sdl/idle-events-after-d452df57d6964edf8b8d6b4acc5f4d84.txt`. No visual capture.

### Overnight held input recovery follow-up

- Started 28 commits ahead of main and zero behind. Archived and fresh offline reviews each passed 18 trials and 1,552 sample pairs. All 18 CSV hashes matched. No physical input, Steam changes or game launch.
- [Held input diagnostic](../../Docs/controls/evidence/held-recovery.md) reproduced 48 missed controller shortcuts and 74 missed desktop shortcuts. All passed after independent release checks. Virtual SDL paused for all three Select+Start orders with Confirm held after Resume. Passed 25 default and 27 SDL CTest cases plus nine timing and recording tests.
- Local captures include `Native/input/build/eve-sdl/timed recordings x8us5zey/diagnostic.md` and `Native/input/build/eve-sdl/held-recovery-after-9064cb7d6f064d1b98fa010f1e17e849.txt`. No visual capture.

### Overnight held adjustment follow-up

- Started 29 commits ahead of main and zero behind. Archived and fresh offline reviews each passed 18 trials and 1,552 paired samples. All CSV hashes matched. No physical input, Steam changes or game launch.
- [Held adjustment diagnostic](../../Docs/controls/evidence/held-undo.md) reproduced incomplete Undo in 80 cases. All 80 now restore the starting value. Virtual SDL stopped a hold on Select+Start and restored 28% from 36% after a separate hold. Passed 25 default and 27 SDL CTest cases plus nine timing and recording tests.
- Local captures include `Native/input/build/eve-sdl/timed recordings ylfk0eyi/diagnostic.md` and `Native/input/build/eve-sdl/held-undo-after-a7bff9ed39b5457ea6abebeaa4a395e6.txt`. No visual capture.

### Overnight Defaults and Undo follow-up

- Started 30 commits ahead of main and zero behind. Archived and fresh reviews passed 18 trials and 1,552 sample pairs each. All CSV hashes matched. No hardware input, Steam edits or game launch.
- [Reset diagnostic](../../Docs/controls/evidence/reset-undo.md) reproduced lost Undo after a second Defaults. All 40 editable rows now pass the change preview, repeated reset, Undo and Discard checks. Virtual SDL preserved the face-button swap through Select+Start and repeated Defaults. Passed 25 default and 27 SDL CTest cases plus nine timing and recording tests.
- Local logs include `Native/input/build/eve-sdl/timed recordings xzi9hiam/diagnostic.md` and `Native/input/build/eve-sdl/reset-undo-after-b588dc86ca7543b8a77ffe720d18080b.txt`. No visual capture.

## Not verified

Deliberate live pad actions, Steam routing, keyboard suppression, gameplay pause, save and subtitle behavior remain untested. No game, viewer, focus experiment or asset test launched. No remaster executable, live listing or restore tested. No fix claimed.

## Assumptions

Keep Phase 1 unchanged. The next test needs the lead to apply the staged per-game layout to an isolated shortcut after Clint approves. Check both Select/Start orders and simultaneous input with the [monitor card](../../Docs/controls/MONITOR.md). No staged file has been applied.
