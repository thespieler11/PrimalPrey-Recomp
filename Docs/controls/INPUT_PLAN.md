# Input and accessibility plan

**Decision for Home Lab AI** — Keep Phase 1 and the original installation unchanged. Develop gamepad support in the independent native host. Use controller output throughout Steam Input. A legacy joystick experiment would need its own approved disposable profile and evidence of useful axes before it could be offered to Clint.

## Verified

The [held input diagnostic](evidence/held-recovery.md) covers access to Pause and Settings while gameplay waits for neutral. The controller and optional desktop paths handle their own shortcuts independently. The desktop session accepts a fresh Esc or an explicitly mapped Settings key even while a movement key or mouse button remains down.

The [menu navigation diagnostic](evidence/menu-navigation.md) checked held directions at seven polling rates, stick jitter and Select+Start during a repeat. The native host waited for neutral before resuming navigation in both synthetic XInput and virtual SDL tests.

Follow-up on 13 December 2026 — See the [original input decision](ORIGINAL_INPUT.md), [Steam Gamepad template](../../staged/controls/steam/README.md) and [live and virtual controller evidence](MONITOR.md). The standalone monitor reached two endpoints on each API and sampled one at a time. All active button combinations below remain to be tested through Steam.

The [controller-only session](CONTROLLER_SESSION.md) handles device selection, pause latching and 21 additional controller routes. Its Select release behavior differs from the raw monitor. The [desktop and controller comparison](evidence/original-keys.md) matched all 37 original input rows to native outputs on Windows. [Mac tests](MAC_TESTS.md) cover earlier builds.

### What the supplied build exposes

Read-only inspection on 13 December 2026, relative to the installed game directory. No game or viewer was started.

| Evidence | Observation | Design consequence |
| --- | --- | --- |
| `PrimalPrey.exe` | SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278` matches [the reference](../../STABILITY-PLAN.md). That review records a DirectInputCreateA import. Printable strings include SDXInput::EnumAttachedJoysticks, SDXJoystick::Update, SDXKeyboard::Acquire, SDXMouse::SetBufferedInput and joy1 through joy32. | Treat joystick support as a lead for a separate test. Button names do not specify an axis layout. |
| `config.cfg` and `config.bak` | Both match the manifest hash `F64C3F15BCB2503ED21259EEFBFBC86206E1CF63DF994194E20BFA29205CCAC9`. 37 bind lines in config.cfg. No joy bindings. | Keep both files intact. [Triage](../../TRIAGE.md) also reports no binding delta in the incident. |
| Input settings | inp_joystick and inp_ffeedback 0, inp_jsensitivity 127, inp_jdeadz_x/y 0. inp_invertx 0, inp_inverty 1, inp_msmoothing 0, inp_msensitivity 77, inp_slope 1.0, game_mouse_sensitivity 1. | Keep legacy values independent of normalized native units. Never infer the effective Y direction or sensitivity from a flag alone. |
| Settings and controls | `Prefs/DinoPrefs.txt` selects the main layout. `screens.scr` lines 88–89, 216, 239–256 and 585 contain Options, key capture, locked-key feedback and key configuration. `readme.txt` lines 84–109 and 118–122 describe rebinding, F1 help and Esc pause/exit with a credits warning. | Preserve a way back, distinguish Pause and Leave mission, and require explicit confirmation for the latter. |
| Session and audio | Printable EXE strings include SGameSession::Pause and SGameSession::SaveConfig. Config has snd_voice 0. | These do not establish a callable pause interface, world saves or a transcript. |
| [Native viewer](../../Native/main.cpp) | WM_KEYDOWN handles arrows, Tab, Space and Esc. Its timer advances animation only in the foreground while unpaused and restored. [Assets](../../Native/assets.hpp) and [rendering](../../Native/render.hpp) contain no gameplay input path. | Keep the viewer and renderer untouched. The viewer's animation clock cannot establish hunt behavior. |

The reference uses WASD movement, arrow turn/look, Shift walktoggle, Ctrl crouch, Esc exit, Tab showmission and F1 showhelp. Enter and Mouse1 share a command. Mouse2 has a nonempty second quoted field. A future read-only importer must preserve line order, both quoted fields, aliases, locked keys, unmapped commands and unknown lines. Never round-trip through a one-command dictionary or write back to the original.

### Prototype and evidence boundary

The [desktop input diagnostic](evidence/desktop-input.md) covers a separate keyboard and mouse session. Controller mode remains on the controller host. The desktop session consumes relative motion once, supports independent pitch sensitivity, preserves arrow look and offers separate Walk and Crouch toggle settings. The SDL adapter filters by window and physical scancode. Neither adapter sends keys or edits Steam.

[Native/input](../../Native/input) builds independently of PreyNative. Its [tests](../../Native/input/tests.cpp) use synthetic structures and call no live controller APIs with valid devices. [Run details](../../AGENT_COMMS/lanes/controls-status.md) distinguish builds and results.

| Input | Native prototype |
| --- | --- |
| Left / right stick | Continuous move / look, optional swap. Positive X right and Y up. |
| WASD / relative mouse | Digital motion wins while nonzero. Normalize diagonals. Add relative mouse counts once to stick rotation. |
| Shift or L3 / Ctrl or east | Walk / crouch state and press edges. The [controller profile](CONTROLLER_PROFILES.md#walk-and-crouch) offers Hold and Toggle separately. |
| Enter, Mouse1 or RT / Mouse2 or LT | Shared primary / secondary actions. Multiple bindings produce one rising edge. |
| Tab or Back / F1 or D-pad up | Mission / help |
| Top row 1 through 9, then 0 | Slot1 through Slot10, in the same order as the left shoulder wheel. |
| R, Q, F, E, M, C, X, I, B, T, N | Corresponding legacy action IDs from the [ledger](../../staged/controls/steam/bindings.csv). Gameplay semantics remain open. |
| Esc or Start / D-pad down | Pause / pause with Settings requested. A simultaneous Settings request wins. |
| Menu | D-pad, left stick or arrows navigate. South or Enter confirms. East or Esc cancels. Cancel wins simultaneous presses. Direction repeats after 350 ms then every 100 ms at most once per update. Confirm and cancel require release. |

[Microsoft's gamepad ranges](https://learn.microsoft.com/en-us/windows/win32/api/xinput/ns-xinput-xinput_gamepad) and [SDL3 axis ranges](https://wiki.libsdl.org/SDL3/SDL_GetGamepadAxis) use opposite vertical signs. Each adapter normalizes signed endpoints before flipping SDL Y. Divide triggers by 255 for XInput or 32767 for SDL. Microsoft [documents the legacy shared trigger axis](https://learn.microsoft.com/en-us/windows/win32/api/xinput/nf-xinput-xinputgetstate). Test the two triggers together.

The initial radial response is zero inside radius d. Outside it, preserve direction and scale the magnitude to `(min(length, 1) - d) / (1 - d)`. Defaults are .20 move and .16 look. Trigger edges default to .55 press and below .40 release. The [profile menu](CONTROLLER_PROFILES.md#trigger-adjustment) adjusts LT and RT separately. Full stick yaw/pitch start at 180/120 degrees per second, with a 50 ms step ceiling to bound jumps. Mouse starts at .08 degrees per count. These are adjustable prototype values. The [profile](../../Native/input/input.hpp) supports independent Y inversion, stick swap and one action per listed physical control. Profile validation rejects unknown actions and invalid tuning. Menu bindings are currently fixed.

## Not verified

- No identified physical pad, deliberate live button activity, hardware hotplug, Steam Overlay, Steam shortcut, rendered remap UI, live keyboard/mouse capture, gameplay or controller-only startup test. Sampled states can miss very short taps. Windows [controller profile persistence](evidence/fractional-deadzones.md) has been exercised with isolated fixtures. Desktop preference storage remains unverified.
- No verified DirectInput device order, useful analog path, live legacy rebinding behavior, pause on focus loss, mid-mission save API, subtitle track or voice coverage. No conclusion about the crash. The main thread owns its focus audit.
- The mapper **requests** pause. No native simulation, menu renderer or save system consumes it yet. A held button or excessive drift can delay arming until neutral. No original file or visual setting is proposed for modification.

## Assumptions

### Native host integration order

1. **One controller source.** Default Windows profile uses a selected XInput slot. Offer SDL3 Gamepad as an explicit alternative for mapped devices. In SDL mode initialize gamepad support, pump events on the host thread, open one selected instance, handle removal/remap and close it on shutdown. Keep that instance until explicit change or removal. Ignore other devices. In XInput mode let the player pick among responding slots, recheck missing slots at a low rate and require reconfirmation on replacement. Do not poll both adapters for gameplay. Present a keyboard-accessible disable/reset path if a drifting pad blocks neutral.
2. **Steam controller mode.** Use a Gamepad layout with ordinary sticks, triggers and buttons, no keyboard/mouse bindings. [Valve describes Windows gamepad emulation](https://partner.steamgames.com/doc/features/steam_controller/steam_input_gamepad_emulation_bestpractices) as an emulated Xbox controller. Follow the XInput path first. Never add the same physical pad via SDL or DirectInput alongside it. Show positional labels with a manual glyph override. Prompt changes follow purposeful activity, ignoring idle drift. Keep real mouse and keyboard available. Verify the actual game process receives one action per press with the launcher in the chain. Leave Steam settings alone.
3. **Desktop events.** Use window-scoped key down/up and relative mouse input while active. Track physical keys separately from localized labels, suppress key auto-repeat on toggles and queue quick edges between simulation ticks. Consume accumulated counts once, including during catch-up. Preserve arrows for keyboard look, optional smoothing off, separate X/Y sensitivity, inversion and hold/toggle controls. Release pointer capture in menus. No system hooks or emulated keystrokes.
4. **Pause and resume.** On loss of activation, minimize, overlay interruption signaled by the platform or selected pad loss, synchronously latch pause for a running hunt, clear pending edges/deltas and reset both mappers. Process even a loss/return between ticks. Suspend simulation, gameplay audio time and captions together. Keep UI events running. Leave an already paused session paused. Route only the menu mapper until neutral and an explicit Resume. Reset gameplay input and timing again on exit. Never synthesize Esc, auto-confirm, auto-resume or infer recovery from window dimensions.
5. **Remap and accessibility.** Use versioned per-profile action IDs. Support two or more sources per action, conflict preview, swap/unbind, reset and undo. Reserve an independent recovery route. Rebind menu navigation separately. Display live stick center, outer range and separate deadzones. Add response curve, trigger thresholds, left-handed layout, scalable text and high-contrast focus indicators independent of world graphics. Keep all legacy actions reachable before claiming parity, using a remappable secondary page for infrequent commands. Validate and save a new generation before selecting it.
6. **Settings and saving.** Pause offers Resume, Controls, Accessibility, Mission, and a separately confirmed Leave. D-pad down opens Settings through pause. Preview, apply or cancel changes without a mission restart where supported. Keep Quick Save unavailable until a versioned world snapshot restores player, actors, mission, simulation clock, random state, inventory and progression equivalently. Then save at a safe tick into a new slot, validate on readback and preserve the previous generation. Require reload and interrupted-write tests on copies. A profile backup is never labeled Quick Save.
7. **Subtitles.** Inventory local dialogue and scripted text first. Map verified cue IDs to reviewed, localized speaker/text and timing data. Use the simulation clock, clear on scene change and seek correctly after restore. Offer size, contrast, opaque backing and optional sound captions with text cues. Keep essential HUD areas visible. Leave unsupported tracks unavailable until reviewed. Do not ship extracted audio or guessed dialogue.

### Clint's Play-Test card · future controls profile only

**Blocked until approval and integration.** Today only [Phase 1](../../PHASE-1.md) is scheduled. Do not repurpose A/B, launch a test executable directly or add a focus switch. Once the lead provides a separate Play-Test entry, use a fresh disposable copy per row with the same approved visuals and mission. Stop on a crash, freeze, unexpected screen change, stuck input or threatened progress.

| Run | Steps for Clint | Pass evidence |
| --- | --- | --- |
| Direct | Select the XInput profile outside Steam. Start with sticks centered. Navigate, cancel, confirm, enter the mission, rest 15 s and move each stick through partial, full and diagonal travel. | No drift, smooth speed range, equal diagonal cap, independent look and a single menu selection. |
| Steam | Repeat using Steam controller mode and the same pad and profile through the approved shortcut. Hold both triggers in the controls monitor. | One logical pad, independent meters, one event per tap, no doubled movement or prompt flicker. |
| SDL | Repeat Direct with only the backend changed. Disconnect while moving, reconnect with stick held, center, then choose Resume. | Pause remains until explicit resume. No stale movement or repeated action. Verify keyboard recovery with pad absent. |
| Settings | Swap a binding, adjust deadzones, invert mouse only, cancel then apply. Reopen the same disposable profile. Check Settings, help, mission, text scale and captions on an identified cue. | Cancel preserves prior values. Apply survives restart. Prompts match assignments. Captions remain readable and pause with the scene. |
| Save gate | Only when enabled on a disposable save. Record mission state, quick-save, move, reload and compare with the recorded state. | Same progress, location, clock and inventory. Prior slot still selectable. No change to the original. |

Report run ID, profile/build, pad model and connection, Steam layout, backend, mission, elapsed gameplay time, last action, expected/observed response, and any screen, audio or progress change. Mark unavailable rows untested. Compare focus handling only against the main thread's separately authorized evidence.
