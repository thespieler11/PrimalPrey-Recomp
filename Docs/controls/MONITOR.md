# Controller Play-Test · 13 December 2026

## Verified

### Offline replay without a controller

The [recording integrity checks](evidence/capture-integrity.md) reject a completed trial if its folder also contains a stop, timeout, pending pick, partial recording or another monitor mode's capture. Keep each original run directory intact. A conflicting folder needs investigation before a new trial.

The [series marker checks](evidence/series-markers.md) compare each available `pick.ready` with the recording backend and the trial on the observation sheet. Offline timing fixtures require a marker on every isolated trial. Human reviews label individual recordings without one.

The [paired replay diagnostic](evidence/paired-replay.md) now compares the two synthetic recordings sample by sample after each passes its own checks. Use matching fixture runs only. Independent human trials use the observation sheets and have separate clocks.

On 13 December, Windows x64 Release passed 19/19 default and 22/22 SDL CTests using MSVC 19.44 and SDL 3.2.28. The joint reviewer accepted the simulated observer fixtures and rejected a keyboard popup, routing change or duplicate on each of 18 rows. The [native timing replay](evidence/windows-offline.md) separately checked 18 captures using the actual synthetic and virtual source names. It does not read or populate any observer sheet. Both backends produced one Pause for each Select/Start pair. Only standalone Select generated Mission on release.

To repeat from a completed `recording_timing` run, choose one `timed recordings ...` folder under the SDL build directory. Use its `slot` and `sdl` subfolders from the same invocation. Run the gaming check first. From the lane root, with `$recordings` set to that directory, run the read-only command below.

```powershell
python Native/input/replay_trials.py "$recordings/slot" "$recordings/sdl"
```

[The replay tool](../../Native/input/replay_trials.py) rejects live sources. It prints a diagnostic only after both sets pass. The fixture also creates deliberately interrupted runs. The replay checks only the nine completed captures per backend. Use the full CTest suite for interruption cases. Keep the separate [real controller checklist](EVE_CHECKLIST.md) for live use.

### Historical live samples and mapper diagnostic

The [native monitor](../../Native/input/monitor.cpp) ran separately from the game. Windows x64 Release, MSVC 19.44, SDL3 3.2.28. The lock reported NOT_GAMING before builds and captures. It polled each live backend separately for five seconds. No window opened, key was sent, Steam setting changed or game launched. Each PNG is a bright offscreen rendering of the strongest sample and run totals. The CSV contains every sample. These are diagnostic captures, separate from game visuals.

| Source | Observed | Evidence |
| --- | --- | --- |
| Live XInput | Two responding slots. First responding slot 1 returned 168/168 samples. Nine distinct right-stick pairs. Max left/right radial magnitude .0334/.0282. | [PNG](evidence/xinput.png) · [CSV](evidence/xinput.csv) |
| Live SDL3 | Two enumerated gamepads. Opened ordinal 0. Received 305/305 samples. Seven distinct right-stick pairs. Max left/right radial magnitude .0334/.0294. | [PNG](evidence/sdl.png) · [CSV](evidence/sdl.csv) |
| SDL3 local virtual device | 12 connected samples plus detach. Both sticks and both triggers, held and released states, three Select/Start orders. Six action edges and four pause requests including removal. | [PNG](evidence/virtual.png) · [CSV](evidence/virtual.csv) |

![Virtual controller capture with independent stick directions and LT at 75 percent, RT at 100 percent](evidence/virtual.png)

**Live interpretation.** Both backends delivered changing samples. All stayed within the mapper's .20 move and .16 look deadzones. Zero movement, rotation, button edges or pause requests. These are two API views. Counts cannot be added to infer four physical devices.

**Active input test.** The [SDL virtual joystick API](https://wiki.libsdl.org/SDL3/SDL_AttachVirtualJoystick) provided a fixture local to the monitor. The monitor supplies [full signed trigger axes](https://wiki.libsdl.org/SDL3/SDL_SetJoystickVirtualAxis), updates SDL, reads the gamepad through the production adapter and invokes Mapper. At step 1 it measured left (.500, .750), right (-.625, .250), LT .750, RT 1.000. Movement became (.4863, .7295). The held sample produced no extra edge. Steps 5, 9 and 11 recorded both Select and Start. The simultaneous sample emitted Pause only. Select first can open Mission before Start arrives. No Steam process participates in this fixture.

CTest passed 2/2, synthetic_input and virtual_controller. The initial detach assertion incorrectly required the shared mapper to stay disarmed. A neutral desktop can immediately rearm it. The corrected test checks disconnected state, a pause request and no held or pressed actions. No mapper behavior was changed. The final detached sample uses a closed handle represented as null.

On Mac, the SDL virtual run also saved [shortcut recordings](../../Native/input/test_recording.py) to two separate directories. Each contained all 13 raw samples plus the same samples routed through one controller session. Select stayed pending on step 4, Start paused on step 5 and the session remained paused through disconnect. The diagnostic never chooses Resume. The original stdout format is unchanged.

The separate virtual session exercised LT, both triggers, RT and release. LT remained active at .50 after crossing its press threshold. [Trigger tests](../../Native/input/test_triggers.py) checked synthetic XInput and SDL rows, including dropped overlap, repeated edges, missing intermediate travel and hysteresis. The CLI accepted a synthetic sweep and rejected the archived virtual run as live evidence.

The [SDL session fixture](CONTROLLER_SESSION.md) recovered short Select and Start taps from queued events when the snapshot was already neutral. The recorder separately checks whether the snapshots can represent those events. It rejected short Select, Start and west face-button taps that ended between polls. Synthetic events covered visible and hidden transitions for each of the 14 digital positions. Guide and Misc1 events also failed the recording check.

Complete LT and RT squeezes between samples on the virtual SDL pad failed the recorder audit. The audit also rejected a hidden press or release ending at half travel and a synthetic trigger event from the other pad. The eight scripted shortcut runs still passed through the event-aware session.

[Stick tests](../../Native/input/test_sticks.py) exercised synthetic XInput and SDL recordings at three sample intervals including the 50 ms ceiling. The CLI accepted two synthetic sweeps and rejected swapped recordings and an archived virtual trace used in place of live evidence.

[Selection tests](../../Native/input/picker_tests.cpp) opened two local SDL virtual gamepads in one process. The second controller was selected on south release. Mirrored responses, secondary button or analog activity, a changed device list and detachment failed the trial checks. Synthetic XInput fields preserved slot 3 when only slots 0 and 3 responded.

A virtual SDL pad returned to rest before the poll on each of its four stick axes and after each trigger reached half travel. The recorder had missed these excursions. The new checks rejected all six and a brief diagonal while retaining the visible sweeps. In a disposable series build, a right-stick deflection during Select then Start preserved both earlier recordings, left 93 samples in `pad-3/input.partial` and stopped before row 4.

A second virtual pad moved and recentered before the next poll. The recorder had missed this input. The updated event check rejected it on all four stick axes and caught a diagonal with both individual components inside the deadzone. A disposable monitor with an injected right-stick excursion during a held pair stopped at 57 recovery samples and left only a partial recording.

The original Mac virtual recorder wrote elapsed microseconds at its fixed 60 Hz step. The two-pad shortcut fixture selected the second device on south release and wrote 250 samples at simulated 20 ms intervals through the same selection and timing code as the Windows recorder. Select first, both held, Start released first and then Select released produced one session Pause with no Mission. The reviewer rejected this file as live evidence. Five timed synthetic recordings passed the observation review with synthetic absent entries and 1.52 s sampled overlap for each pair. A synthetic popup report stopped the review. Tests rejected short holds, incomplete captures, clock gaps and halved camera speed.

In both a single virtual `together` trial and the series, two resting sticks at radii .199984 and .159971 once failed review at step 25. The four-decimal coordinates put them outside the default deadzones. With the new precision both trials passed. The Python check agreed with compiled `sticksCentered` on 188,752 synthetic samples near the two boundaries on Mac.

The [host recovery test](../../Native/input/test_recording.py) recorded 246 virtual SDL samples including a 1.28 s pair overlap, one removal, selection on a new instance ID, three separate Resumes and a single final Mission. The offline reviewer rejected the virtual source as live evidence. [Synthetic Windows rows](../../Native/input/test_recovery.py) covered the same XInput slot after reconnection, changed SDL IDs and both staggered and simultaneous pair releases.

The recorder now includes the selection method and session movement and rotation. [Synthetic trials](../../Native/input/test_trials.py) rejected fixed selection, a changing endpoint count, missing session motion, dropped movement and nonfinite output in the eight-run review.

The recovery fixture held slight movement-stick X, camera-stick Y and LT input inside neutral for all 65 paired samples. Raw values remained visible while gameplay was suspended. The synthetic XInput driver agreed with the SDL virtual data within .0001 on sticks and .0021 on triggers. The reviewer rejected injected stick drift and trigger pressure on Pause and Resume.

In disposable Mac builds, an injected second XInput slot mirrored Select and Start during the first pair. The old virtual recovery run completed all 246 samples. The updated recorder left only 40 samples in `recovery.partial`. [Driver tests](../../Native/input/driver_tests.cpp) checked one read per slot, secondary trigger pressure, separate resting sticks on three virtual SDL pads, a brief diagonal outside the deadzone and handle release on selection loss.

The [optional button sweep](#optional-button-sweep) compared 1,000 virtual SDL samples with synthetic XInput. Nine direct actions, two different wheel pages with centered cancellation and one Settings request matched. The [reviewer](../../Native/input/check_buttons.py) rejected a virtual file as live evidence. Mutation tests included a swapped wheel, action on centered release, repeated press, missing pause and an extra Start.

The Mac `--virtual --series` fixture produced eight 250-sample recordings with the same SDL instance ID. Each passed its scripted gesture checks and failed live source validation. Tests also checked the generated sheet against the staged template and refused a second series in the same folder.

The combined reviewer passed nine synthetic XInput trials with initial slot 1 and reconnect on 0, and nine synthetic SDL trials with changing instance IDs. The two-sheet command matched 18 synthetic trials and rejected a second XInput set in the SDL position. A synthetic popup on the second sheet stopped the review before any trial results printed. The four-column review also stopped on a reported change of mode or duplicate input during recovery, including when the other sheet was incomplete. Single-sheet review rejected a different recovery backend, a different initial XInput slot, a reused folder, a missing keyboard observation and a reported recovery popup.

The [Mac timing fixture](MAC_TESTS.md) reproduced a second pad sending a trigger during a controller pick. Both synthetic XInput and virtual SDL stopped before selection. Additional runs stopped when another pad pressed Select during a pair. Each left a diagnostic reason and a partial file. The game picker still allows analog drift so the player can reach Controls. With no endpoint, the first synthetic slot test incorrectly wrote a missed-pick marker. Both backends now distinguish an empty ten-second wait from an idle pad. Both recorded the first trial when the pad appeared one second late.

Both fixture backends ran four simulated recovery timeouts. With no pick, the reviewer identified the missing first pick. With the endpoint still present, it reported a south press at 8.507 s where it expected selection loss. The remaining cases stopped after loss without a second pick or with the final Select still held. None passed. These were simulated inputs, times and observations.

The timing fixture injected SDL mapping events before the first pick and on the other virtual pad during a held pair, plus a Steam handle notification before the second pick. Recovery now stops on all three. A separate test crossed the selection loss with a 101 ms gap. Both backends stopped and kept the partial, as they did on a missed interval mid-pair and a late wakeup that cut the recording short. A 100 ms interval was retained.

The [optional disconnect cue](#optional-disconnect-cue) ran against growing synthetic XInput and SDL files on Mac. It printed the cue after a valid pair and second Resume. A 900 ms pair or a simulated stop withheld the cue on both backends. All observations were simulated.

On Windows, a separate writer thread kept a synthetic recovery partial open and flushed three chunks 350 ms apart. The watcher read the growing file and issued one cue per backend. When the sheet changed to report a keyboard popup before the final chunk, the watcher stopped without a cue on both backends. These four cases used Python file handles and real polling intervals. The native monitor's file sharing during a live Steam session remains unverified.

A disposable Mac fixture treating every failed XInput read as an absent slot produced identical 336-sample recovery files for a disconnected slot and a simulated read error. With the current diagnostic, status 5 on the selected slot at loss or another slot during selection stopped recording with a partial and a note. Status 1167 still represented an absent slot. The Windows cross-build checked the numeric constants against its MinGW headers.

With Guide already held on a virtual SDL pad and the button-down event removed from the fixture queue, the sampler previously finished recovery. New snapshot checks blocked an initial pick with Guide held and stopped during the pair when Guide was held on the selected or secondary pad. Guide still produced no gameplay button.

## Not verified

Physical identity, which device Clint intends, deliberate live travel, simultaneous live triggers, hardware disconnect, Steam routing and on-screen keyboard behavior are unverified. Two enumerated endpoints could include emulated devices. Polling intervals vary and can miss short taps. This monitor does not inspect desktop content. Only an eyes-on check establishes keyboard visibility. The shared timing loops have Windows and Mac fixture coverage. No original game input or stability claim.

## Assumptions

Use the [short EVE checklist](EVE_CHECKLIST.md) for the eight isolated runs and one recovery run per backend.

### Repeat offline

Run from the lane root with the existing ignored SDK or an approved equivalent. This preflight uses CMake 3.22+ and requires Python 3.9+ so the reviewer tests cannot silently drop out. With the [local package check](PACKAGING_PLAN.md#offline-package-check), expect **25 default tests and 29 SDL tests**, including `host_routes`, `launcher_package`, `controller_trials`, `recovery_watch`, `retry_trials` and, in the SDL build, `recording_timing` and `shortcut_recording`. These commands use synthetic slots, archived data and virtual pads. The fixture sets process-local hints to disable the Windows and Mac hardware drivers before SDL initialization. No physical gestures or PNGs are required for this step.

```powershell
function Confirm-ControlsIdle {
    $state = powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane controls
    if ($LASTEXITCODE -ne 0 -or $state -ne 'NOT_GAMING') { throw "$state" }
}
Confirm-ControlsIdle
$sdk = (Resolve-Path 'Native/input/build/sdk/SDL3-3.2.28' -ErrorAction Stop).Path
foreach ($variant in 'default','sdl') {
    $build = "Native/input/build/$variant"
    $options = @('-DPREY_INPUT_SDL=OFF')
    if ($variant -eq 'sdl') {
        $options = @('-DPREY_INPUT_SDL=ON', "-DSDL3_DIR=$sdk\cmake")
    }
    Confirm-ControlsIdle
    cmake -S Native/input -B $build -G "Visual Studio 17 2022" -A x64 -DCMAKE_REQUIRE_FIND_PACKAGE_Python3=ON @options
    if ($LASTEXITCODE -ne 0) { throw "Configure failed for $variant" }
    Confirm-ControlsIdle
    cmake --build $build --config Release
    if ($LASTEXITCODE -ne 0) { throw "Build failed for $variant" }
    Confirm-ControlsIdle
    ctest --test-dir $build -C Release --output-on-failure --no-tests=error
    if ($LASTEXITCODE -ne 0) { throw "Tests failed for $variant" }
}
```

### Optional diagnostic captures

Skip this historical comparison for the 18-trial handoff. It polls live endpoints outside the shortcut and cannot establish Steam routing. For a separately approved diagnostic only, use the same idle check and fresh output names. A live exit code 2 means zero connected samples, 1 means an error and 0 means samples received or fixture passed.

```powershell
$build = 'Native/input/build/sdl'
foreach ($mode in 'xinput','sdl','virtual') {
    Confirm-ControlsIdle
    $base = "$build/$mode-$(Get-Date -Format yyyyMMdd-HHmmssfff)"
    & "$build/Release/pad_monitor.exe" "--$mode" "$base.png" | Set-Content -Encoding ascii "$base.csv"
    if ($LASTEXITCODE -ne 0) { throw "Monitor result $LASTEXITCODE" }
    python Native/input/summarize_capture.py "$base.csv"
}
```

For a specific live device append a zero-based XInput slot or SDL enumeration index (0–3) after the PNG path. Default XInput pins the first responding slot. Default SDL pins the first enumerated gamepad. Each invocation ends automatically. The native executable writes a new PNG only when given a filename. Redirect stdout to keep the CSV. `devices` is the observed live count or the fixture's presence in virtual mode. `armed` is mapper readiness. Button and action masks are hexadecimal bitsets indexed by [Control and Action](../../Native/input/input.hpp).

### Eight trials in one launch

For the [EVE checklist](EVE_CHECKLIST.md), use one private shortcut launch per backend for the eight five-second trials. Use a separate launch for recovery. Give each series a **new** folder under an existing parent. The monitor refuses any existing folder, even an empty one.

```text
--xinput --series "H:\Controls Trials"
--sdl --series "H:\SDL Trials"
```

The monitor creates `trials.csv` with planned folders `pad-1` through `pad-8`. Recovery has no run ID yet. Each line starts with both observations `unobserved`. Keep the trial order handy. Watch Steam throughout, including between trials. On a keyboard popup, mode change or duplicate response, stop touching the pad, let the monitor time out and record the problem. Retain the sheet and partial files. Never continue after an adverse observation.

Keep each planned folder intact, including `pick.ready`. If a review reports a mismatch or unfinished `pick.pending`, stop and check the original sheet and folder together. Leave the evidence unchanged. A standalone `--record` pick has no planned cue. Check each “no series marker” row against your individual recording notes before proceeding. A missing marker on a planned run needs investigation.

For each row press south alone for about a quarter second, then release. Keep both sticks centered and triggers released throughout selection on all pads, including between trials and on reconnect. Wait half a second, perform the indicated gesture, then center. Release starts a new five-second recording with a fresh mapper and controller session. The next pick opens when that recording closes. If the console is hidden, space south taps about eight seconds apart. Each pick has a ten-second timeout. A held button cannot start the next trial. The same endpoint must be picked each time and the enumerated controllers must stay in the same order. SDL retains its handles between trials.

After the series, use direct observations for each row. Numbered folders are planned in advance, so check for a completed `input.csv` in each. An unfinished capture leaves a partial file and later folders may be missing. For an isolated timing or gesture mistake, retain the old run and use the [single recording](#private-shortcut-recording) with `pick` in the existing folder. Replace only that row’s run ID and record fresh observations. Keep the same pad, backend and layout. Never reuse observations. Review the first eight rows before starting recovery.

### Diagnosing an interrupted recording

Keep the entire run folder. When a controller check stops a picked series, retry, single pick, button sweep or recovery, the monitor saves a short reason in `stop.txt` beside the partial. This file helps when Steam hides the console or a delivered event stops recording before another CSV sample. Startup, external library and file errors can leave no note. An absent note does not clear a failure.

| Evidence | Next check |
| --- | --- |
| `stop.txt` with another controller or ambiguous input | Check for a mirrored endpoint or another active controller. Verify the Steam Gamepad route. Do not select a numeric index to bypass the check. |
| No controller detected, or all disappeared | Check that the chosen backend can see the pad and that the approved shortcut still has its Gamepad layout. No selective retry marker is issued. |
| XInput slot read failed | An unexpected API error leaves controller presence unknown. Check the Windows input path. Do not count this as disconnect or as an idle slot. |
| Sampling gap or recording ended short | The 100 ms limit was exceeded. Keep the partial. Check for stalls before another attempt. Do not use a pick timeout retry. |
| Unsupported SDL button held | Check Guide and buttons outside the 14 mapped positions on every pad. A held button can be visible without a new press event. |
| SDL mapping changed during recovery | Check the Steam layout and all connected endpoints, even if the selected controller stayed connected. A remap or Steam handle change stops the recording even before selection or while reconnecting. |
| Unexpected motion during selection | Check drifting sticks and both triggers on every pad. The recording checks the default .20 and .16 radial limits and trigger travel below .40. SDL also checks delivered motion between polls. |
| `pick.timeout` and a header-only `input.partial` | If the observer confirms a missed south pick and routing was clean, use the [retry planner](#retrying-only-missed-rows). A timeout cannot identify the cause on its own. |
| `recovery.partial` | Record the run folder and both observations on row 9. Use the [full review](#reviewing-the-complete-set) to locate the first missing or unexpected step. |

The recovery diagnosis counts picks, transitions to no selection, paused-to-running changes and samples reporting Mission. A missing selection loss can mean the endpoint stayed present. It says nothing conclusive about the cable or wireless link. The reviewer rejects every partial, including one with a complete-looking sequence or a completed CSV beside it. A reported keyboard popup, routing change or duplicate input stops the review before any diagnosis. Keep all earlier observations.

### Retrying only missed rows

Use this option **before recovery**, only after confirming an ordinary timing or gesture mistake. Stop on any keyboard popup, mode change, duplicate input or unexplained controller behavior. Leave the original sheet and recordings in place. Enter both observations for every attempted row, including a missed south pick. Leave rows that never started unobserved.

```powershell
python Native/input/prepare_retry.py --expect xinput 'H:\Controls Trials\trials.csv'
python Native/input/prepare_retry.py --expect sdl 'H:\SDL Trials\trials.csv'
```

Use only the command for the affected backend. The [planner](../../Native/input/prepare_retry.py) reads all nine rows, checks the existing recordings and creates a separate `retry-<backend>-<milliseconds>.csv` beside the original. It prints the affected gestures in order and the exact shortcut options. A completed recording can qualify for a repeat when the pair order or duration missed the target, trigger overlap or intermediate travel was insufficient, or the clockwise sweep missed a direction or intermediate travel. For a single mistimed pair, the reviewer reports which button it sampled first, the interval until it saw both, and the sampled overlap. The together trial still requires both first seen in one sample. A silent stick, inconsistent session actions, missing observations on an attempted row or a backend mismatch blocks the plan.

A ten-second pick timeout with an endpoint present on the last poll in the current series leaves a header-only `input.partial` and a `pick.timeout` marker naming the trial and backend. The planner can include that row and later rows that never started. Other incomplete recordings need investigation. A timeout does not establish why the pick failed.

1. Confirm the printed order, controller, routing and layout. Keep the generated sheet unchanged until recording ends. Use the printed `--xinput --retry "…"` or `--sdl --retry "…"` options on the same private shortcut.
2. Perform **only** the listed gestures in a single launch. Pick again with south for each. Observe Steam continuously. The monitor checks the generated sheet before polling, creates new run folders and refuses to overwrite any old one.
3. Record fresh keyboard and routing observations for the new IDs. The other rows retain their original IDs and observations. Use the new sheet in place of `trials.csv` for the [interim, full and joint checks](#reviewing-the-complete-set). Recovery still uses the original backend folder. If another gesture was missed, plan from the latest sheet. Keep every earlier sheet for diagnosis.

### Private shortcut recording

For the lead after approval, set the private monitor shortcut's launch options to one of these forms. Substitute an existing disposable output directory. Use `pick` to select the pad by button, or a confirmed slot or ordinal (0–3) to pin it by number. The numbers here are examples. This mode also supports eight separate launches if preferred.

```text
--xinput --record "H:\Controls Trials" pick
--sdl --record "H:\Controls Trials" pick
--xinput --record "H:\Controls Trials" 1
--sdl --record "H:\Controls Trials" 0
```

With `pick`, connect the intended pad before launch. Release every button, wait a moment, then deliberately press and release only the south face button (A on Xbox) within ten seconds. The five-second trial begins on release. Leave about half a second at neutral before the test input. No input from the selection press is routed to the session. Use one backend per set. A missing selection, ambiguous press, more than four endpoints, changed trial roster or sampled buttons, stick movement outside default deadzones or triggers at .40 or higher on another endpoint abort the run. During selection the recorder requires neutral sticks and triggers on every endpoint. SDL also rejects conflicting south events, other button presses and delivered stick or trigger excursions between samples. During recording it rejects another pad’s button-down event, trigger event at or above .40 or stick event outside the default radial deadzone. Stick checks start from the previous snapshot and apply axis events in delivery order. An intermediate diagonal can fail a trial even if both snapshots look centered. If the run fails, inspect the device list and mapping before retrying. Do not bypass an ambiguous result by guessing a number.

The numeric mode skips selection and observes only the pinned pad for actions. Neither mode establishes physical identity or rules out activity between samples. Each successful launch records five seconds into a new `pad-<Unix milliseconds>` subdirectory. It refuses a directory collision. Use only the completed `input.csv`. A leftover `input.partial` indicates an incomplete run. SDL recording aborts on a selected-device removal, remap or Steam handle change event. For a selected pad, both shortcut and recovery recording abort if a queued digital button down or up contradicts the next snapshot or a delivered event names an unsupported button such as Guide. The shortcut also rejects SDL trigger events when the .55 press or .40 release transitions cannot be reconstructed from successive snapshots. On the selected device, an SDL stick movement outside the default radial deadzone or trigger travel reaching .40 between two resting samples also stops the recording. Each channel is checked separately, so one visible sweep cannot conceal activity on the other stick. Recovery checks selected stick events and requires resting triggers while a controller is selected. During recovery the monitor tracks the two axes of each other stick together, independently for each SDL instance. The gamepad mapper still ignores Guide. Steam may intercept a button before SDL sees it. This includes a tap completed between samples. Repeat more slowly. The CSV remains a snapshot record. XInput has no event cross-check here. Reconfirm the device and layout before starting a fresh trial. Record the directory name and keyboard observation after each trial. No stdout redirection or PNG path is needed. Restore the prior shortcut options after testing.

Shortcut files preserve enough significant digits on all four stick channels to recover the native float values. The reviewer rounds the radius and limit to single precision as the mapper does. The original stdout format stays at four decimal places. Older files can misclassify sticks extremely close to a deadzone. Keep the current monitor and reviewer together.

Shortcut recordings append `elapsed_us`, starting at zero and summing the intervals between samples before any camera time clamp. Live mode uses a monotonic clock. Timed live checks require 4.9–5.1 seconds of samples with increasing timestamps and gaps no larger than 100 ms. A gap failure needs a new recording.

The eight isolated trials require current recordings with `selection=pick`. The reviewer compares all four session motion fields against the default mapper on each row and checks the picked endpoint count. A numeric selection is labeled `fixed`. Older recordings and numeric choices can still use the individual button, stick and trigger checks.

The other extra columns identify the pinned slot or SDL instance within this run, pressed and held session actions in hex, pause request and pause latch, and numeric menu and wheel state. An SDL ordinal is an enumeration position. The instance ID may change between runs. No session output is sent to a game or Steam. For a headless Mac check use `pad_monitor --virtual --record <existing-directory>` in the SDL build, with no index. Append `pick` for the two-pad virtual trial. Both outputs are labeled `SDL_virtual`.

### Optional button sweep

After the nine-run check, the lead can use one additional approved shortcut launch per backend to cover the other twelve standard buttons. Keep the same controller and private layout. Set options to `--xinput --buttons "H:\Controls Trials"` or `--sdl --buttons "H:\SDL Trials"`. Use the usual south press and release to pick within ten seconds. The 20-second recording begins on release.

Keep sticks centered and triggers released. Press each control for about half a second and release fully before the next. Allow about a second per position. Start with a fresh south press.

| Order | Controls |
| --- | --- |
| 1–4 | South, east, west, north (Xbox A, B, X, Y) |
| 5–8 | Left stick click, right stick click, LB, RB |
| 9–12 | D-pad up, right, left, down |

Finish at rest. Stop immediately on any keyboard popup, mode switch or duplicate response. Record both observations with the run ID. Restore the prior shortcut options, layout and override. Use the observed values from the [sheet instructions](#reviewing-the-complete-set) in place of the example below.

```powershell
python Native/input/check_buttons.py 'H:\Controls Trials\pad-123\buttons.csv' --keyboard absent --routing controller
```

The check requires a separate picked sweep with at least two samples per press, a neutral gap, no extra actions, the correct wheel while each shoulder is held and Settings only on the last press. The session stays paused. Keep any `buttons.partial` file for diagnosis. Neither the sweep nor a five-second file can substitute for the other. This test covers centered cancellation. The [compiled route test](../../Native/input/route_tests.cpp) separately exercises sector choices.

### Integrated host recovery

After the [eight trials](EVE_CHECKLIST.md), use the same approved private shortcut for one additional run per backend. This mode exercises the [automatic drivers](CONTROLLER_SESSION.md#driver-entry-point) and the real headless pause menu. It does not launch a game. Allow up to 60 seconds. Change only the shortcut options, keeping the same controller, layout and backend-specific output folder.

```text
--xinput --recover "H:\Controls Trials"
--sdl --recover "H:\SDL Trials"
```

1. Center the pad. Tap south once to pick it. Release fully and wait half a second. Tap south again for Resume. Leave a short neutral gap between gestures.
2. Hold Select, add Start after half a second and keep both down for about two seconds. Release both. Tap south to Resume. Stop on any keyboard popup, mode change or duplicate input.
3. With all controls at rest, disconnect the test pad only. Wait two seconds and reconnect it. Once it is ready, repeat the two separate south taps to pick and Resume.
4. Tap Select alone, release and leave the pad centered. The monitor ends half a second after Mission. Record whether the keyboard appeared throughout. Restore the saved shortcut settings after testing or on failure.

Keep all other pads at rest. The [recovery monitor](../../Native/input/recovery_audit.hpp) checks responding secondary slots and SDL gamepads while a selection exists. Another button, stick outside the default deadzone or trigger at .40 or more stops the recording. The monitor releases the extra SDL handles on selection loss. The game driver itself still polls only its selected device after picking. The CSV describes the selected input only, so keep the monitor build ID with the run. A quiet second device cannot rule out system commands or changes between samples.

Use the actual folder and observation (`absent`, `seen` or `unobserved`). A timeout or recording error leaves `recovery.partial`. Keep it locally for diagnosis. A completed file still needs review.

```powershell
python Native/input/check_recovery.py 'H:\Controls Trials\pad-123\recovery.csv' --keyboard absent
```

The [checker](../../Native/input/check_recovery.py) requires two picks separated by loss, three explicit Resumes, no simulation on those confirmations or while paused, at least one second of sampled pair overlap, Mission only on the final release and half a second of quiet afterward. Use the current monitor and reviewer together. Recovery files now include raw lx, ly, rx, ry, lt and rt. Leave both sticks and triggers at rest throughout recovery. The reviewer checks each selected sample, even on Pause and Resume, against the default .20 and .16 stick deadzones and trigger travel below .40. It compares the stick radius and limit at the mapper’s single precision. A pick or missing selection has no raw sample. Older files lack these columns and require a new recovery run. Gaps over 100 ms while a pad is selected invalidate the recording. The device ID may change after loss. Observe physical disconnection and the effective layout separately. Some virtual endpoints may stay connected, in which case the trial cannot establish recovery. No trace establishes physical identity or keyboard visibility. The [combined reviewer](../../Native/input/check_trials.py) reads the recovery folder from the last row of [trials.csv](../../staged/controls/steam/trials.csv).

### Optional disconnect cue

If a second terminal can stay visible alongside Steam without switching focus, use the [read-only watcher](../../Native/input/watch_recovery.py) **instead of** the interim command just before the recovery launch. Use the latest sheet, including a retry sheet when applicable. Choose the matching line.

```powershell
python Native/input/watch_recovery.py --expect xinput 'H:\Controls Trials\trials.csv'
python Native/input/watch_recovery.py --expect sdl 'H:\SDL Trials\trials.csv'
```

1. Wait for the eight-run review to succeed and the waiting message. Launch the indicated private shortcut within two minutes. The watcher ignores old folders. It prints the new run ID and checks the backend. Keep watching Steam directly.
2. Perform recovery steps 1 and 2 above. After the second Resume leave the pad at rest. Wait for **disconnect now** before step 3. On any error, popup, mode change or duplicate input leave the pad connected and stop input, even if the cue appears. Let the monitor time out. Enter both observations and the run ID even on failure.
3. The cue ends the watcher. Complete steps 3 and 4 within the original 60 seconds, then run the full review. Only a completed recording and both observations can pass.

The watcher reads complete lines from one growing `recovery.partial` and closes it between checks. It checks order, timing, sampled overlap, raw axes, host output and initial XInput slot using the full review's checks through the second Resume. It waits for two growing snapshots after south release. A changed sheet, stop note, stalled file for two seconds or less than ten seconds remaining blocks the cue. The watcher cannot stop the monitor or detect a later failure. Concurrent file access on Windows and visibility beside Steam have no Mac verification. If using a single display where the terminal would obscure Steam, use the usual interim command and recovery instructions.

### Reviewing the complete set

Use one fresh [four-column sheet](../../staged/controls/steam/trials.csv) per backend. Record the folder name and both observations after each trial. Leave an unknown observation as `unobserved`. A missing observation blocks a pass. Keep any older three-column sheets as historical evidence.

| Column | Passing observation | Stop immediately, even if no file finished |
| --- | --- | --- |
| keyboard | `absent` throughout the run | `seen` for any keyboard popup |
| routing | `controller` for controller mode throughout with no duplicate response | `changed` for any mode switch or pointer response, `duplicate` for a doubled response |

The monitor cannot see Steam or the desktop. Record what the observer actually saw. Check the active per-game layout separately and never assume a quiet trace rules out pointer or keyboard output. The older five-button command below reviews only the keyboard observation.

While recovery is blank, use the matching interim command to catch a wrong backend before disconnecting the controller. After recording the ninth result, review the full sheet.

```powershell
python Native/input/check_trials.py --expect xinput --before-recovery 'H:\Controls Trials\trials.csv'
python Native/input/check_trials.py --expect sdl --before-recovery 'H:\SDL Trials\trials.csv'
python Native/input/check_trials.py 'H:\Controls Trials\trials.csv'
```

Only the full review checks all nine observations and requires a distinct recovery folder, a matching backend and the same initial XInput slot. A different slot after reconnect is allowed. The reviewer does not compare SDL instance IDs between processes. Check pad identity and the effective Steam layout directly. A reported keyboard popup, mode change or duplicate response stops review before any recordings are read. Once the observation sheets pass, the reviewer lists the first recording error for each affected trial across both sheets. Check the run IDs and indicated button order before deciding which individual gestures need another recording. A selection mismatch needs a device and layout check. The first valid recording is the reference and may itself be wrong. No passing rows print on failure.

After both backends finish, check the two sheets together. Supply XInput first. The following command prints the run folders and results side by side. It requires both full sheets in separate folders and checks for the expected backend in each recording before printing results.

```powershell
python Native/input/check_trials.py 'H:\Controls Trials\trials.csv' --sdl 'H:\SDL Trials\trials.csv'
```

The two sets must satisfy the same gesture checks independently. Timings, measured travel and endpoint numbers can differ. Record the actual device and layout separately. The command cannot tell whether Steam loaded the same layout twice.

### Clint's eyes-on Play-Test

After the lead applies the [approved monitor layout](../../staged/controls/steam/README.md) to a private test shortcut, repeat short captures as needed. Start centered, move each stick, then check both triggers simultaneously. In separate runs test Select alone, Start alone, both orders and a held simultaneous press. Release to neutral after every trial. Observe Steam directly for the keyboard. Stop on any keyboard popup or duplicated input. Report run name, device, connection, Steam layout, observed order and whether the keyboard appeared. A successful capture requires one chosen controller, expected values, no repeated edges on hold and no keyboard popup. Keep this exercise separate from Phase 1.

### Independent stick trials

Use two separate five-second default shortcut recordings on the same chosen endpoint. Keep buttons and triggers released. Start centered. On the first run slowly push the left stick to the top, rotate clockwise once around the rim through all diagonals back to the top, then center. Leave the other stick at rest. On the second run repeat with the right stick. Substitute the actual run directories in left then right order.

```powershell
python Native/input/check_sticks.py 'H:\Controls Trials\pad-101\input.csv' 'H:\Controls Trials\pad-102\input.csv'
```

The [checker](../../Native/input/check_sticks.py) requires sampled travel through .30–.70 and ordered visits within 18 degrees of the eight directions and back to up at radius .80 or greater. It checks neutral endpoints, the resting stick against the default deadzone, trigger values below .05 and no buttons or actions. It compares raw mapper movement against the radial curve. Timed recordings also check yaw and pitch against the recorded interval, default rates and 50 ms clamp. Older files only support an inferred common time step. No recording establishes the in-game camera response, exact path between samples, full physical range or any custom profile. Report both peak radii and the first failed check if applicable. Keep trials separate from the trigger and keyboard observations.

### Independent trigger trial

Use one separate five-second shortcut recording with sticks centered and no buttons. Start with both triggers released. Slowly squeeze LT, add RT, hold both, release LT while keeping RT down, then release RT. Use the actual run directory in place of the example.

```powershell
python Native/input/check_triggers.py 'H:\Controls Trials\pad-123\input.csv'
```

The [checker](../../Native/input/check_triggers.py) requires at least two samples with both actions held, independent press edges, the specified release order and at least one intermediate value between .05 and .95 per trigger. It checks .55 press and .40 release hysteresis. Current shortcut recordings keep six decimal places on triggers and check the inclusive press and hold boundaries. Earlier four-decimal recordings can round to a threshold from either side. A pass describes sampled travel only. Keep this file separate from the five keyboard observations.

### Offline review of the five live button trials

For shortcut recordings save a CSV named `eyes.csv` alongside the run directories. Replace each blank with the corresponding directory name and update the last column only from direct observation. Leave unknown results as `unobserved`. Record `seen` and stop immediately on any popup, even during the first trial.

```csv
trial,run,keyboard
select,,unobserved
start,,unobserved
select-first,,unobserved
start-first,,unobserved
together,,unobserved
```

```powershell
python Native/input/check_pairs.py --review 'H:\Controls Trials\eyes.csv'
```

Review requires five distinct completed **timed** recordings and five explicit `absent` observations. In each of the three pair trials, hold both for about two seconds. At least one second must separate the first and last samples showing both down. It checks raw and session masks on every step, including Mission on standalone release only, one Pause on the first Start, pause retained through release and no menu or wheel activity. The tool accepts the observer's account and cannot independently see Steam. The Mac tests used synthetic observations only.

For a separate input-only check, including older untimed recordings, the lead can review saved CSVs from the private monitor shortcut. Use the same selected device and backend for all five. Keep sticks centered and triggers released. Take one trial per file. Begin and end at neutral. For each ordered pair, hold the first button until the other joins it. For the final trial, press together. Hold each pair for about two seconds. Untimed files cannot establish duration. Record the keyboard observation separately for each file. Stop if the keyboard appears.

```powershell
python Native/input/check_pairs.py --select select.csv --start start.csv --select-first select-start.csv --start-first start-select.csv --together together.csv
```

The [checker](../../Native/input/check_pairs.py) compares raw monitor edges, readiness and pause requests. It requires the same reported source and slot or ordinal, uninterrupted samples, the requested order, release and no extra buttons. Staggered releases are allowed. An observed same-sample pair cannot establish exact physical timing. The monitor reports Mission immediately on Select first. The [host session](CONTROLLER_SESSION.md) separately delays Mission until release.

Exit zero in input-only mode covers the sampled patterns only. A device label cannot prove physical identity or Steam routing. The checker cannot see the overlay, prove the absence of keyboard commands or detect events between samples. Record **seen**, **absent** or **unobserved** for each keyboard check. Unobserved stays open.
