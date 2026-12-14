# Controller-only host prototype

## Verified

### Pause while another button remains held

After attachment or Resume, the controller session waits to see Start and D-pad down released individually. Once a shortcut has been observed up, a new press can pause even while Confirm or Select remains held. A stale D-pad down cannot turn a fresh Start into Settings. Settings wins when both presses are fresh. Other gameplay actions still require full neutral. See the [held input diagnostic](evidence/held-recovery.md).

### Radial selection

The [wheel boundary diagnostic](evidence/wheel-edges.md) checked both approaches to all 15 boundaries. After the first highlight, the stick must travel more than three degrees into a neighboring sector to switch, including on the release poll. Returning below the activation radius or inside the look deadzone clears the highlight immediately. Reopening the wheel starts with the nearest sector.

### Gameplay prompt data

The [controller prompt diagnostic](evidence/controller-prompts.md) followed each prompt through synthetic XInput and virtual SDL. Both the default and remapped profiles produced the expected action or direction on all 37 ledger rows. This covers the data consumed by a future renderer. No glyphs or overlays were drawn.

### Controller selection

The [XInput read failure diagnostic](evidence/xinput-slot-errors.md) covers a failed poll during selection and play. Any unreadable slot cancels discovery for that tick. A failed read of the chosen slot pauses play, clears the sample and requires selection and Resume again. The driver never switches to a second controller automatically.

The [two-pad diagnostic](evidence/controller-discovery.md) reproduced a missed tap in the direct SDL host. Both the driver and the direct host now pass button events to the picker through the same path. A second pad's brief South tap, a brief Select or Start press, or a Guide hold disqualified the pick in virtual tests. After release, an isolated South press and release selected the intended pad and left the menu paused.

### Switching input backends

The [Windows handoff diagnostic](evidence/calibration-handoff.md) switched a single host between synthetic XInput and virtual SDL in both directions. Applied calibration survived the switch and reconnect. Pending selection, uncommitted calibration, a latched toggle and a pending Select release cleared. A switch during recovery kept the choice pending.

### Windows host dispatch

The [host route diagnostic](evidence/host-routes.md) matched the 21 additional actions to lines 20–40 of the hash-checked original configuration. All 21 had different first command fields and empty second fields. The [native audit](../../Native/input/host_route_audit.cpp) exercised synthetic XInput in both Release builds and virtual SDL in the SDL build. Each trace used one continuous driver session, starting with controller selection and an explicit Resume.

- Six direct controls emitted exactly one edge on press, kept the corresponding action held without repeating the edge and cleared it on release. Holding south through Resume emitted no gameplay action.
- The 15 radial positions previewed the correct wheel and sector. Only shoulder release emitted the action. Keeping the stick deflected until recentering produced no repeat or camera movement. A simulated overlay interrupted an open wheel and left the host paused.
- The [read-only comparison](../../Native/input/review_host_routes.py) joined the recorded gesture and action labels with the [binding inventory](../../Native/input/binding_inventory.py). It rejected a substituted action, a live source label, a duplicate and an incomplete trace without printing a passing result.

### Session behavior

The [paused menu diagnostic](evidence/paused-menu.md) covers Guide and other unmapped SDL buttons. Like Select and Start, they disarm paused menu actions until release. Keep forwarding both joystick and gamepad events while paused so the adapter can catch repeated Guide presses. An event from another pad cannot veto the selected pad's confirmation. No desktop output or change to Steam shortcuts is involved.

[ControllerSession](../../Native/input/controller.hpp) takes a single selected device and normalized Pad. Its output contains native gameplay actions, menu events and radial selection state. It strips every non-gamepad bit before mapping and reads both triggers from analog channels. There is no key, cursor, Guide or keyboard-overlay output.

[Session tests](../../Native/input/controller_tests.cpp) cover Select alone, Start priority across overlaps, a held pair, neutral gating, menu navigation boundaries, selection changes, focus loss between samples, disconnection, analog controls and all 15 radial choices. The raw [monitor](MONITOR.md) still reports Mapper edges on press for comparison. The session defers Mission until Select release. Overlapping Start cancels Mission in both orders, including the same sample. A Select release **sampled** before a later Start counts as a separate command. For the event-aware SDL path, a complete Select tap and a complete Start tap within one poll interval collapse to one Pause.

| Controller input | Session output |
| --- | --- |
| Left stick, right stick | Move, look |
| LT, RT | Secondary, Primary |
| L3, east | Walk, Crouch |
| Select release, Start | Mission, Pause |
| D-pad up, down | Help, Settings through pause |
| West, south, R3, north | LegacyR, LegacyQ, LegacyF, LegacyE |
| D-pad left, right | LegacyM, LegacyB |
| LB and right stick | Slot1 through Slot10 in order, corresponding to 1 through 9 then 0 |
| RB and right stick | LegacyC, LegacyX, LegacyI, LegacyT, LegacyN |
| Paused | D-pad or left stick navigates, south confirms, east cancels |

The [ledger](../../staged/controls/steam/bindings.csv) labels 16 rows supported by the default mapper and 21 added in the session. Legacy names identify original binding rows only. Mission and radial choices are one-shot `pressed` bits. The new IDs follow the original Action values, so existing diagnostic masks retain their meanings. Use 64-bit masks when serializing.

On Mac the [virtual fixture](../../Native/input/monitor.cpp) passed through `pollSDL` and the session. It exercised Mission on release, Start priority in all three orders, a held pair, confirmation without gameplay leakage, a radial choice, Pause while Select and the stick remained held, and removal with an open handle. Changing the virtual gamepad's face-button mapping while Select was pending produced a remap event. The session cleared selection, dropped Mission, suppressed the newly mapped held button and required reconfirmation and neutral before Resume. Synthetic event tests also covered Steam handle changes and unrelated devices. These additional checks run separately from CSV sampling.

With gamepad events enabled, the Mac virtual fixture delivered a complete Select tap between neutral snapshots. The original poll missed it. Forwarding SDL events produced Mission once. A second interval containing both presses and both releases produced only Pause. Synthetic tests exercised both press orders, all four final snapshots, unrelated devices, repeated downs and interruption. With a stick still deflected after Resume, the virtual device delivered a short pair entirely between snapshots. After a digital release this now pauses once, suppresses Mission and keeps Resume blocked until neutral. Synthetic tests also covered trigger drift.

The table shows the defaults. Synthetic stick tests also exercised swapped movement and look, click actions, camera inversion, custom speed and deadzones, menu navigation and wheel orientation. An invalid change left a pending Select release intact. A valid change cleared pending input and required Resume.

The Mac SDL fixture held the movement stick near .30 after Resume. A fresh D-pad down opened Settings and south confirmed while Resume remained blocked. A .35 movement deadzone then allowed neutral and Resume. The synthetic tests also exercised Start with Select held during drift. Buttons held on entry stay suppressed. Before initial neutral, release all digital buttons to enable the pause shortcuts even if an analog trigger is drifting. While paused the D-pad and face buttons can work independently of drift. Stick navigation waits for neutral.

The [compiled route test](../../Native/input/route_tests.cpp) takes each controller intent from the ledger, applies it to a fresh session, and compares the result with `session_output`. All 37 passed on Mac through synthetic XInput fields and again through an SDL virtual joystick, including analog directions and the 15 wheel sectors. The [inventory reader](../../Native/input/binding_inventory.py) joined 37 synthetic bind lines with these routes. Its tests preserved empty and additional fields, aliases, non-ASCII bytes, trailing flags and original line endings. A file with the wrong SHA-256 was rejected.

[Controller selection tests](../../Native/input/picker_tests.cpp) used two synthetic endpoints per backend. Held startup buttons, mirrored presses, another button on either pad, a changed roster and interruption all prevented selection. After a successful pick on release, the session still required neutral and a separate Resume confirmation on reconnect.

The integrated [ControllerHost](../../Native/input/controller_host.hpp) passed [36 interruption orders](../../Native/input/host_tests.cpp) covering focus loss, minimize and overlay, including duplicate notifications. A synthetic XInput reader polled only the selected slot. Interruption discarded an uncommitted draft and a pending Mission. Applied tuning survived reselection. The Mac SDL virtual pad picked itself on south release, required a second confirmation, paused on two short overlapping taps, resumed and detached while Select was pending. No simulation frame was returned for Pause or Resume.

In Pause and Controls, either Select or Start suppresses simultaneous navigation and confirmation until release. The host tests checked a held south button during staggered release, a virtual SDL pair between polls with south pressed at the next poll, and an attempted Apply with both buttons held. The draft remained available for a fresh Apply.

After an initial neutral poll, Resume previously accepted south with a trigger down. Synthetic XInput and virtual SDL reproduced the problem. Resume now checks both sticks and triggers again on confirmation and requires south alone. Tests include swapped stick deadzones, separate trigger thresholds and a held south during recentering. Release and press south again to retry. Controls remains accessible during drift.

A complete SDL east tap between polls previously allowed a simultaneous sampled south press to Resume or Apply. Both regressions reproduced on Mac. Cancel now wins on an armed menu and a held south cannot confirm on the next tick. Select and Start still suppress both events, preserving the draft.

The [driver tests](../../Native/input/driver_tests.cpp) exercised sparse synthetic XInput slots, simultaneous presses, cancellation of an interrupted pick, poll loss and explicit slot loss. Only the selected slot was read after picking. Two SDL virtual pads exercised discovery, release of the unused handle, queued Start, simulated Steam handle changes, removal via events and via polling, and reselection on a new instance ID.

A virtual SDL West tap that finished between polls now produces one LegacyR press with no held bit. Brief East and opposite-shoulder taps on a wheel release both cancelled the choice. A quick D-pad down opened Controls. Brief south taps between polls could neither confirm an edit nor Resume. [Profile tests](../../Native/input/profile_tests.cpp) covered duplicate events, aliases, unbound positions and swapped clicks.

The SDL virtual driver previously lost a second West press and RT squeeze when both controls released and returned to their held positions between snapshots. Both actions now fire once on that poll. A further unchanged poll produced no press. Synthetic tests checked 4,096 combinations of starting holds, ordered button and trigger changes and final snapshots with both controls assigned to Primary.

The [SDL driver test](../../Native/input/driver_tests.cpp) lost two trigger presses before the event fix. LT completed between polls and RT returned to half travel. Both presses now arrive once. Only RT stays held. After dropping below release, returning to the same half travel leaves RT up. Profile tests exercised asymmetric thresholds, shared bindings, unbound triggers, interruption and ignored events from another pad.

[Driver tests](../../Native/input/driver_tests.cpp) changed from synthetic XInput slot 1 to 3 and between two attached virtual SDL pads using Pause. Select and Start blocked an attempted switch. A held south on the destination pad could not take over. The SDL driver dropped the old handle, retained the applied toggle preferences and required a fresh pick and Resume.

The [SDL driver test](../../Native/input/driver_tests.cpp) reproduced an unwanted Resume after a brief West press ended before the south confirmation snapshot. The corrected session stayed paused for that tap, each of six analog excursions and a diagonal spanning two polls. A separate confirmation after release resumed. The session tests checked all 13 other digital controls, swapped deadzones and asymmetric trigger release values.

## Not verified

Physical gestures, the Steam shortcut and overlay, menu rendering and simulation remain unverified. The diagnostic checks native action identity. It does not execute the original commands or establish gameplay semantics. The [profile menu and storage](CONTROLLER_PROFILES.md) run headlessly. A Steam global chord or external mapper can still display the keyboard. Use the [isolated Steam checklist](../../staged/controls/steam/README.md) before offering the layout.

## Assumptions

### Driver entry point

For automatic discovery, use one [XInputDriver or SDLDriver](../../Native/input/controller_driver.hpp) for the lifetime of a player. Both accept the same optional menu and initial profile as the host. Read the host through `driver.host()`. The drivers already call pick, update and the menu. Use the lower-level entry point below only if the embedding program manages its own polling.

- Deliver interruptions immediately through `driver.setInterrupted(reason, present)`. Poll once with `driver.tick(seconds)` on the input thread after each event batch. Keep ticking in menus. Skip simulation for an empty result. Selection, reconnection and Resume each consume their tick.
- XInput on Windows scans up to four slots while choosing and polls only the chosen slot afterward. Read `driver.failedSlot()` before the next tick to distinguish a failed poll from a known disconnect. Forward known slot loss with `driver.lostSlot(slot)`. A replacement between polls without notification can look like the same pad.
- For manual discovery, use `readXInputSlot`. An empty optional means the roster is unknown. Call `host.pick({})` to discard the gesture and retry the full scan. A disconnected Pad inside the optional is an ordinary vacant slot. Reserve `readXInput` for the selected pad, where both outcomes suspend gameplay.
- For SDL, initialize gamepad support, enable gamepad events and forward the host's events in order with `driver.handleEvent(event)`. A true result means selection was lost. Window focus, minimize and overlay notifications still require explicit interruption calls. The [SDL driver](../../Native/input/sdl_driver.cpp) opens the candidates, retains the chosen handle, and releases it on loss. Enumeration or open failure throws and cancels the pending pick. Stay paused and retry discovery. Destroy the driver before SDL shutdown. The virtual-only discovery option is for headless tests.

### Integrated host entry point

1. Construct one `ControllerHost host(Backend::XInput)` or choose `Backend::SDL3`. The defaults are memory-only. For persistence, call `auto setup = openControllerSettings(root, ProfileRecovery::Prompt)` and pass `setup.menu` and `setup.profile` as the second and third arguments. See [profile recovery](CONTROLLER_PROFILES.md#controller-recovery).
2. Forward each change immediately with `host.setInterrupted(reason, present)`. Use separate `Interruption::FocusLost`, `Minimized` and `Overlay` signals. Never infer overlay closure from focus return. Feed SDL events through `handleSDLInputEvent(host, event)` including while paused. A reported removal, remap or Steam handle change invalidates the affected selection. Use `host.invalidate(device)` for explicit platform loss notifications.
3. While unselected and unblocked, call `host.pick(pads)` using the [selection instructions](#controller-only-selection-and-reconnect). On ambiguity ask for a fresh gesture. Close unused handles and end the tick on selection. Initial pick and reconnection stay paused. Resolve any pending Recovery page first. Wait for neutral and a separate confirmation of Resume.
4. On subsequent ticks call exactly one of `pollXInput(host, seconds)` or `pollSDL(host, handle, seconds)`. An empty optional means skip the simulation step, including on Resume. Keep menu rendering active using `host.menu()` when paused with a selected controller. A value contains the gameplay frame and wheel presentation state. Consume it once, before processing the next event. Drop elapsed pause time. A profile storage exception leaves the host paused for retry.
5. Use `host.paused()` for immediate interruption handling. Read [physical release hints](CONTROLLER_PROFILES.md#showing-why-resume-is-blocked) from `host.pausedAnalog()` without polling again. The host already consumes menu events. The rules below describe its lower-level components for embedders using them separately.

### Changing the active adapter

Use [ControllerHost](../../Native/input/controller_host.hpp) directly when the embedding application owns both adapters. The convenience drivers each own a fixed backend. The host has no device handles and cannot determine which adapters the application has initialized.

1. Check that the destination adapter is available. Let the player finish or abandon any draft and stop polling the current adapter. Release old handles in the embedding application. Keep the controller in gamepad mode.
2. On the input thread, call `host.switchBackend(destination)`. A change returns true, clears selection and leaves the session paused. Requesting the current backend returns false without resetting the draft. An invalid enum throws before any change.
3. Continue forwarding interruption reasons. While blocked, skip discovery and gameplay. Use `host.backend()` to route the next complete device list and subsequent samples through one adapter. Ignore old device events. Never forward a selection sample to gameplay.
4. Wait for all digital controls to be released. Require a fresh south press and release to select the controller, resolve any outstanding recovery choice and require a separate Resume. The applied profile and its saved generation stay with the player. If the new pad has different drift, repeat [idle calibration](CONTROLLER_PROFILES.md#checking-idle-drift).

### Resolving gameplay prompts

Include [controller_prompts.hpp](../../Native/input/controller_prompts.hpp) and call `gameplayPrompts(host.profile(), action)` for the applied profile. Refresh cached prompts after profile selection or Apply. Resolve the physical positions to the player's chosen glyphs and localized labels separately. Keep paused menu navigation and controller selection on their own fixed controls.

| Gesture | Information for the renderer |
| --- | --- |
| Button | Use the indicated physical button or trigger. Its gameplay duration depends on the action. |
| Hold or Toggle | Show the active Walk or Crouch behavior alongside the assigned button. |
| Release | Mission fires when Select is released. Start takes priority during overlap. |
| Stick | Use the indicated stick and physical direction. Positive Y means up. Inversion is already accounted for. |
| WheelRelease | Hold the indicated shoulder, aim the indicated stick at the one-based sector, then release the shoulder. Sectors start at the top and increase clockwise. Use the supplied sector count. |

Keep all returned alternatives available. An empty list can mean an unbound action or a disabled camera axis. If yaw or pitch speed is zero, explain that setting instead of suggesting a rebind. The selector stick still works on the wheels. The lookup never polls devices, changes routing or emits a desktop command.

### Lower-level session

1. The host starts a session with an explicitly selected XInput slot (0–3) or SDL instance ID (nonzero). Call [pollXInput(session, seconds)](../../Native/input/xinput_pad.hpp) for Windows XInput or pump SDL events on the host thread and call [pollSDL(session, handle, seconds)](../../Native/input/sdl_pad.hpp). Each returns a ControllerFrame. A null or mismatched handle reports a lost selection. Poll one backend only. Supply the selected source every tick, including a disconnected Pad on loss. Other sources are ignored. A replacement in the same XInput slot between polls cannot be identified from state alone.
2. For SDL, enable gamepad events and forward events from the host pump to `handleSDLInputEvent(session, event)` before polling. The helper includes device handling and tracks digital gameplay presses and releases and processes LT and RT travel for the selected pad. Start and Settings become available after digital release even when analog drift prevents gameplay arming. Select requires full arming. Drain events before each poll. One poll emits at most one Mission or Pause. Digital presses for the same action coalesce per poll, including shared bindings. A previously held action can fire again once every source releases. SDL events can establish that release between polls. A snapshot alone cannot distinguish a quick release and second press from a continuous hold. Digital holds come from the snapshot. Select still resolves against the final snapshot so a Start in the same batch takes priority. Trigger events and the final snapshot advance the same per-trigger press and release thresholds in order. A full squeeze between polls can produce one press without a hold. Wheel entry, menu confirmation and XInput still require sampled input. A complete shoulder tap cannot pick a sector on its own. The recorder continues to reject button transitions absent from its CSV. A true result means the selected instance was removed, remapped or received a new Steam handle. Stop simulation immediately, discard pending input and reconfirm the controller. The helper leaves handle lifetime and the event queue to the host.
3. Call `setActive(false)` immediately on focus loss, minimize or overlay interruption and suspend simulation whenever `paused()` is true. Call `setActive(true)` only after all interruptions end. A removal clears selection. Close stale handles and use `select` after explicit reconfirmation. A focus return or device change leaves the session paused.
4. Feed only the menu while paused through the same update method. Wait for neutral and an explicit Resume selection, then call `resume()`. On SDL, keep forwarding both button and axis events while paused. A second mapped button press, a trigger reaching its release threshold or a stick crossing its radial deadzone in the same batch blocks Resume even if the final snapshot shows only south. Release and confirm again. These short analog movements do not navigate the menu. Confirm can also activate other items. The host decides which item is selected. The first neutral gameplay sample rearms without emitting an action. Settings takes priority over Pause when both are requested.
5. Hold one shoulder, point the right stick at least .55 from center, then release the shoulder while pointing. Slot one is up. Subsequent sectors run clockwise in equal steps. Returning to center on release, pressing east, holding both shoulders or switching shoulders mid-selection cancels. Ordinary gameplay output is suppressed during selection. Pause or Settings interrupts it. Ordinary controls wait for neutral after release or cancellation. Start and Settings remain available while the stick recenters. This is input logic only.

### Controller-only selection and reconnect

For SDL, keep joystick button events as well as gamepad events in the pump. Pass the full queue once through `driver.handleEvent(event)` or `handleSDLInputEvent(host, event)` before each discovery poll. With the direct host, keep all candidate handles open and pass the full `readSDL` snapshots to `host.pick`. The snapshots carry held extra buttons separately from action bindings. A raw button mapped to Guide can veto selection if SDL omits a repeated gamepad press. It cannot select a device or emit an action. No input event here can change Steam's global shortcuts.

To change pads without disconnecting, press Start on the current pad. From Resume, go up once to Change Controller and confirm with south. Both [drivers](#driver-entry-point) return to discovery on the next tick. Release the buttons on all controllers, then press and release south on the desired pad. Wait for neutral and confirm Resume separately. No gameplay tick runs during the change. The applied profile carries over. Active toggles and pending actions clear.

Show the picker whenever `host.selected()` is empty, including after a menu action. If managing handles directly, release the old handle when the selection clears. This route requires input on the current controller. It cannot detect a physically disconnected pad that still appears connected to Steam. For the [recovery trial](MONITOR.md#integrated-host-recovery), use a physical disconnect and record what happened. A menu change cannot stand in for a disconnect.

Use [ControllerPicker](../../Native/input/controller_picker.hpp) on an active selection screen. Feed one complete vector of connected pads per poll in stable order on one backend. Use the slot or SDL instance ID in each Device. Call `reset()` on focus loss or remapping, even if the endpoint list appears unchanged. Never reuse background input. After all digital buttons are up, press and release south alone on one pad. An ambiguous gesture requires a fresh release and retry. Ignore analog drift during selection so digital recovery stays accessible. Selection requires sampled buttons. The SDL driver also forwards button-down events to veto a mirrored or extra press even if it ends before the next sample. A short tap alone cannot select a device. XInput sees snapshots only.

Use the returned Device to construct a new session at startup or call `session.select(device)` after removal. Stop selection polling and close the other handles. Discard picker events and do not forward the gesture into the menu or gameplay. Require a new neutral sample and a separate Resume after reconnection. Analog activity alone never chooses a device.

### Stick settings in the native host

Use the [controller-only menu](CONTROLLER_PROFILES.md) for a complete draft, remapping and persistence. To change only tuning, pass a `StickSettings` value when creating a session or copy `session.sticks()` for a draft. Apply on confirmation with `session.setSticks(draft)`. Restore defaults with `session.setSticks({})`. Each successful apply pauses, clears pending actions and requires neutral and explicit Resume. Poll `paused()` after applying. Invalid deadzones outside 0–.95 or speeds outside 0–1080 degrees per second throw `std::invalid_argument` and preserve the previous state. Cancel by discarding the draft.

With `swapSticks` enabled, the right stick moves, navigates menus and clicks for Walk. The left stick controls the camera, the wheel and the LegacyF click. The wheel requires at least .55 deflection outside the look deadzone. Y inversion changes camera pitch only. Start, Select, shoulders and D-pad stay fixed. No per-game Steam edit is required.

### Local command review for the lead

After compiling the default and SDL Release targets in the [offline build instructions](MONITOR.md#repeat-offline), use the following commands from the lane root. Use the same `Confirm-ControlsIdle` function. The native diagnostic only uses test devices. The Python comparison reads both traces and the pinned config and prints the reduced report above.

```powershell
foreach ($variant in 'default','sdl') {
    $build = "Native/input/build/$variant"
    Confirm-ControlsIdle
    $rows = & "$build/Release/host_route_audit.exe"
    if ($LASTEXITCODE) { throw "Host route audit failed for $variant" }
    $rows | Set-Content -Encoding ascii "$build/host-routes.csv"
}
Confirm-ControlsIdle
python Native/input/review_host_routes.py 'H:\Primal Prey Recomp\Primal Prey\config.cfg' Native/input/build/default/host-routes.csv Native/input/build/sdl/host-routes.csv
```

After integration, run from the lane root on EVE with the reviewed original available. This reads the config once, checks the [pinned digest](INPUT_PLAN.md), checks the staged table and prints JSON to stdout. Keep the output local and outside Git. No executable, configuration write or Steam change is involved.

```powershell
python Native/input/binding_inventory.py 'H:\Primal Prey Recomp\Primal Prey\config.cfg'
```

Inspect each `session_ids_for_review` entry against the matching `line`, `original_input`, `quoted_fields` and `suffix`. The reader accepts an unquoted binding name and one or more quoted fields, preserving escapes. It leaves any subsequent unquoted flags uninterpreted. The `raw_line` string preserves each bind line byte for byte when encoded as Latin-1 after JSON decoding. Other lines stay in the original only. Unexpected order, hash or ambiguous quoting stops the review. Leave the original intact and report the failing check.

Compare `identical_quoted_fields` with `shared_session_outputs`, particularly Return and Mouse1. Check Mouse2 and every other `nonempty_additional_fields` entry separately. Equal text alone does not establish runtime behavior. For each route record the reviewed action name, context, press/hold/release behavior and evidence or leave it unresolved. Share only approved conclusions. No raw game config is needed in Git.
