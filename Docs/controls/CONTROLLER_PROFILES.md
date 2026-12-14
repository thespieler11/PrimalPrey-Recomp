# Gamepad profiles and pause menu

## Verified

The [newer profile diagnostic](evidence/newer-profile.md) reproduced a stale recovery choice and an older build publishing settings above a checksummed newer format. The native store now protects those generations. A player can still choose temporary defaults or the last verified controls.

The [handoff diagnostic](evidence/calibration-handoff.md) exercised disconnects, backend changes and recovery with a complete but unpublished profile. The host kept applied calibration and discarded unfinished edits on controller loss.

The [calibration preview diagnostic](evidence/calibration-preview.md) checked all 32 combinations of affected controls and stick orientation. One Undo restored the prior draft, including an earlier manual edit. Both calibrated saves reopened on the opposite backend.

The [idle calibration diagnostic](evidence/idle-calibration.md) covered 187 threshold settings and noise at four polling rates. Both controller drivers gave the same suggestions with swapped sticks. The check left the draft and saved profile unchanged.

The [drift recovery diagnostic](evidence/recovery-drift.md) identified each physical stick and trigger that kept Resume blocked. Synthetic XInput and virtual SDL both allowed D-pad recovery while all four analog inputs were away from rest.

The [recovery prompt diagnostic](evidence/recovery-prompt.md) verified that a save completed during review required a fresh controller choice. The session stayed paused through confirmation. Defaults wrote nothing until Apply.

The [Windows conflict diagnostic](evidence/profile-conflicts.md) verified that a stale Apply preserves the paused draft and the active profile. Two writers in one process starting from the same generation produced one new save and one conflict.

The [Windows migration diagnostic](evidence/profile-migration.md) passed six migrations from formats 1 through 3 to format 4 across synthetic XInput and virtual SDL. Both drivers preserved the old generation and reloaded the upgraded remap.

The [Windows restart diagnostic](evidence/profile-restart.md) verified remaps, mode persistence, reserved buttons and nested interruptions across separate processes. Both builds preserved the verified generation when a newer save was incomplete.

[ControlsMenu](../../Native/input/controls_menu.hpp) is a headless menu for the [native controller session](CONTROLLER_SESSION.md). On Mac a virtual SDL gamepad opened Controls at about .30 movement drift, increased the deadzone from .20 to .35, applied it and resumed through the menu. The original diagnostic CSV stayed byte-identical.

[Menu tests](../../Native/input/menu_tests.cpp) drove a synthetic pad through a face-button swap, inversion, reset, undo, save, reload into a fresh session and explicit Resume. They also exercised shared actions, unbinding, cancel, a missing save directory, retry, removal and a focus loss between polling Confirm and handling it. The stale confirmation did not apply the edit.

[Profile tests](../../Native/input/profile_tests.cpp) tried each action through the Count sentinel at all 26 editable positions. The session accepted 372 assignments and rejected 694, including the four desktop look actions at each position. Every accepted combination kept Start plus Select on Pause and menu Confirm on south. Every refused edit preserved a pending Select release. All 37 default routes still passed the [staged table](../../staged/controls/steam/bindings.csv).

[Storage tests](../../Native/input/store_tests.cpp) exercised separate generations, stale checksums, partial writes, unsupported versions, invalid bindings and rollback in disposable build directories. Both original generations remained readable after publishing a restored copy.

The synthetic menu recovered from RT resting at .47. After adjusting LT to 30% press and 15% release and RT to 80% press and 50% release, the test exercised independent edges, overlap, release and neutral after an interruption. The old default profile used in the migration test matched the earlier version 1 output byte for byte.

[Synthetic sweeps](../../Native/input/tests.cpp) checked 13,212 combinations of radius, deadzone and curve. A swapped, inverted profile gave .125 movement and −.30° pitch in 10 ms at half of each stick’s post-deadzone travel. The menu still navigated at half travel. The version 2 migration fixture matched a saved Mac profile from the previous build byte for byte.

The [virtual SDL test](../../Native/input/monitor.cpp) measured a drifting left stick near .30, predicted zero movement with the draft .35 deadzone, and measured full upward look and LT before Apply. [Synthetic XInput](../../Native/input/driver_tests.cpp) reached Test during drift and lost the readings on slot loss. Menu tests checked trigger hysteresis, peak reset, inverted and swapped draft response, Select and Start blocking reset, and interruption.

[Profile tests](../../Native/input/profile_tests.cpp) exercised all four Walk and Crouch mode combinations, shared sources, swapped clicks, brief trigger presses, wheel cancellation and reset on interruption. A version 3 migration fixture matched a previous default Mac save byte for byte. The virtual SDL driver used D-pad navigation to apply both toggles, latched them with brief taps and cleared them with Select and Start. The menu restart test moved Crouch to south and retained its mode after Undo, Apply and reload.

## Not verified

There is no rendered settings screen, physical controller test, approved gameplay integration or Steam observation here. File tests ran on Mac and Windows. No process crash or real loss of power was induced. The checksum detects accidental changes and offers no authentication. The [host route review](evidence/host-routes.md) establishes native action identity only.

## Assumptions

### Host integration

`ControllerSetup::sourceVersion` reports the verified format at startup. Defaults have no source version. If `needsMigration()` is true, explain that Apply will save a new generation in the current format. Opening or leaving the menu preserves the original. The startup metadata stays fixed for that session.

1. Use a dedicated existing per-player settings directory outside the installation, Steam and save data. Keep one writing process. Call [openControllerSettings(root, ProfileRecovery::Prompt)](../../Native/input/controls_menu.hpp) and pass `setup.menu, setup.profile` to the chosen driver. Default construction remains memory-only. A fresh empty root starts with defaults. A clean restart selects the latest verified generation. The returned `generation` identifies the startup copy. The menu's `savedGeneration()` tracks later Apply operations.
2. For unreadable newer generations, render [controller recovery](#controller-recovery) from the live menu after selection. Startup uses temporary defaults with no source version or generation until the player chooses. A missing or inaccessible directory is a separate error. Stay paused.
3. Forward every poll result once to `menu.update(session, frame)`, including empty results while paused. Continue delivering focus and SDL device events immediately. A changed pause epoch invalidates an outstanding draft and its menu events. Handle interruptions before acting on a frame. Suspend simulation while paused and discard the entire Resume sample. Do not also dispatch menu events elsewhere.
4. Render `page()` and `row()` using the enums in the menu header. Preview `draft()`, `position()`, `candidate()`, `canUndo()` and `canSwap()`. Use the [binding preview](#binding-preview) to show when a proposed change would remove the last controller source for an action. The player can deliberately leave a gameplay action unreachable. Recovery and menu controls remain reserved.
5. Catch `ProfileConflict` at the host boundary. Keep the player paused and show that the saved settings changed. Keep the draft available for comparison. Let the player cancel or reopen settings and review the current copy before reapplying edits. Repeated Confirm on a stale draft cannot replace a newer save.
6. For other storage errors, stay paused and offer retry or discard. An interruption that left a new reservation requires reopening and choosing recovery. Saving is synchronous on Apply. A successful Apply returns to Pause, including after recovery from drift.

### Controller recovery

Check `menu.newerProfile()` during recovery and after returning to Pause. If present, show the generation and format, disable Apply and explain that a compatible build is needed to save in this directory. Leave inspection, Undo, Discard and explicit Resume available. The warning takes precedence over a migration offer for an older verified copy. A controller-only session can continue with the selected recovery settings. Its draft cannot displace the newer file.

On `Page::Recovery`, read `menu.pendingRecovery()` each frame. Show the skipped count and the generation and format of `latest` if present. For an older format explain the upgrade on Apply. The rows are Cancel, Defaults and, only with a verified copy, Last Verified. Start on Cancel. Up and down wrap. South alone confirms. East cancels. Interruptions and controller reselection return the highlight to Cancel.

When `menu.recoveryChanged()` is true, explain that settings changed during review and ask the player to choose again. Show the refreshed choices even if the skipped count has fallen to zero. Confirmation checks the same revision as Apply. A valid choice loads the profile into the paused host without writing it. Release and confirm Resume separately. On `Page::RecoveryCancelled` return to the launcher and discard this host. Cancellation cannot start gameplay.

The one-argument opener throws `ProfileRecoveryRequired` if it skips generations. The direct `LastVerified` and `Defaults` policies select immediately from the current scan. Use `Prompt` for interactive decisions so the player reviews the same save that gets loaded.

### Default navigation

Choosing Defaults when the draft already matches the defaults leaves Undo intact. The host can mark pending edits with `menu.changedRows(host.profile())` and preview the effects of Defaults and Undo with `menu.defaultsRows()` and `menu.undoRows()`. Each bit represents one editable row. Binding bits start at `index(SettingsRow::FirstBinding)` in logical route order. An empty pending edit set says nothing about whether a profile needs saving or migration. See the [reset diagnostic](evidence/reset-undo.md).

Undo treats one continuous direction hold as one adjustment. It restores the exact value from before the hold, including a fractional deadzone. A sampled release or a reversal starts a separate edit. Select+Start stops repeats and preserves the draft. See the [held adjustment diagnostic](evidence/held-undo.md).

Hold a direction to step immediately, then repeat after 350 ms and every 100 ms thereafter. The D-pad or arrow keys take priority over the movement stick. Small stick movements around a diagonal or the activation threshold keep the current direction steady. After Select+Start, release the direction and center the stick before navigating again. See the [menu timing diagnostic](evidence/menu-navigation.md).

Press South alone to confirm a menu choice. A direction or another button pressed alongside South can block confirmation, even if SDL reports a quick tap between polls. Release both and confirm again. East still cancels. Select and Start still suppress menu actions. Analog drift can block Resume while leaving Controls available for adjustment. See the [mixed-button diagnostic](evidence/isolated-confirm.md).

| Context | Input and result |
| --- | --- |
| Gameplay | Start opens Pause. D-pad down opens Controls. Select stays fixed on Mission release. Start wins the pair. |
| Pause | Up or down chooses Resume, Controls or Change Controller. South confirms. East keeps the game paused. |
| Change Controller | Release all buttons, pick with south on the intended controller, then confirm Resume separately. The applied profile stays with the player. |
| Controls | Up or down wraps. Left and right move deadzones to the next whole percentage in that direction, adjust camera speeds by 5 degrees per second, or turn inversion and stick swap off and on. South on a binding opens its choices. East discards the draft. |
| Test | West starts an idle check. North previews eligible suggestions in the draft. South resets the meters and clears advice. East returns to the same row. |
| Binding | Cycle with directions. South accepts a candidate or previews a conflict. East backs out. Unbound appears after the last action. |
| Conflict | Cancel is selected first. Share adds another source. Swap is offered for one existing source. East returns to the candidate. |
| End of Controls | Undo reverses one edit. Defaults resets the draft. Apply validates and selects it. Discard returns to Pause. Confirm again on Resume after neutral. |

The [route table](../../Native/input/controller_profile.hpp) separates 11 direct controls with held state from 15 radial release positions. The two radial pages can exchange assignments. Held and one-shot actions cannot exchange timing. Multiple direct controls bound to one action produce one edge until all release. Swapping sticks moves the click bindings with their functions. East always cancels a wheel. The menu keeps fixed inputs even when the gameplay bindings change.

### Binding preview

Use the [gameplay prompt lookup](CONTROLLER_SESSION.md#resolving-gameplay-prompts) with `preview.profile` to show proposed controls, `menu.draft()` to show accepted edits, and `host.profile()` for gameplay. Keep active hints unchanged until Apply.

On Binding or Conflict, call `menu.previewBinding(BindingEdit::Assign)` for assignment, Share or Unbound. Use `BindingEdit::Swap` for Swap. An empty result means the choice changes nothing or is unavailable. Cancel leaves the current draft alone. Recompute when the selection changes.

Use `changedSources` to highlight affected rows. For each index compare `menu.draft().bindings[i]` with `preview.profile.bindings[i]`. Resolve swapped stick clicks with `preview.profile.physical(i)`. The `lost` action bits identify actions losing their last controller source. The `restored` bits identify actions becoming available again. For a full summary before Apply, use `menu.draft().unassignedActions()`.

For example, assigning Crouch to South in the default profile leaves Crouch on East too. Share removes the only source for LegacyQ. Swap moves LegacyQ to East and keeps both actions available. The [headless diagnostic](evidence/binding-preview.md) covers these choices and Undo.

### Walk and Crouch

In Controls, use Walk Mode or Crouch Mode just before the first binding. Left chooses Hold and right chooses Toggle. Hold follows physical input. Toggle keeps the action active until the next press. Both default to Hold. The mode belongs to the action, so it follows a remap. Multiple bindings still produce just one press until released. When consuming the session frame, use `gameplay.held` as the requested state. The `pressed` bit still marks each accepted physical press, including a press to turn a toggle off. Do not toggle again in the game.

Wheels and recentering suppress output. They leave an existing toggle unchanged, and east cancelling the wheel cannot change Crouch. Pause, opening Controls, an interruption, changing profiles and losing selection clear both active states. Only the preferences persist. The original game's treatment of Walk and Crouch still needs a separate review.

### Stick response

Move Curve and Look Curve use left and right to choose Linear, Quadratic or Cubic independently. Both default to Linear. After the deadzone, the chosen curve uses the remaining fraction of travel, its square or its cube. At half travel this gives 50%, 25% or 12.5% output. All three preserve direction and full speed. Curves follow movement and camera when swapping sticks. Menu navigation stays linear and the wheel uses the stick’s physical radius. A zero camera speed still requires centering the camera stick before arming.

### Showing why Resume is blocked

After polling, read `host.pausedAnalog()` for the selected controller. Omit the hints when the result is empty. Use the physical sides even if the player swaps movement and look. Show each applicable instruction together.

| Reading | Instruction |
| --- | --- |
| `!leftCentered` | Center the left stick. |
| `!rightCentered` | Center the right stick. |
| `!ltReleased` | Release LT. |
| `!rtReleased` | Release RT. |

Use the active profile for Resume hints and the draft for the Test page. If drift persists, the player can navigate to Controls with the D-pad and adjust the affected deadzone or trigger release threshold. Stick travel at the deadzone counts as centered. Trigger travel must fall below the release threshold, even if the trigger has never crossed its press threshold.

`atRest()` describes only the current analog sample. Release held buttons and wait for a fresh Resume confirmation. Keep checking the host's gameplay output because a short event between polls can also block Resume.

### Testing the draft while paused

Choose Test in Controls, just after the last binding. From Move Deadzone, five Up taps wrap to Test. While the page is open, read `menu.analogTest()` after each poll. No second poll or device is needed. The optional clears on leaving the page, interruption or device loss.

- Rest the controller. Read each physical stick’s raw X/Y, radius and peak radius. South resets the ranges to the current sample. Leave it still to measure idle variation, then reset and sweep both sticks. The low and high X/Y values are per-axis extrema. Diagonal radii can exceed one.
- Read LT and RT travel, peaks and latched down states. Resetting ranges preserves trigger hysteresis. The indicators follow the draft thresholds. The centered and released flags describe the draft analog inputs only. They cannot authorize Resume.
- Compare the predicted movement vector and camera degrees per second with the physical inputs. The prediction includes swap, deadzones, curves, speed and inversion. It has no simulation time step. Sweeps cannot navigate or change settings on this page.
- Press east to return. Existing edits and Undo survive. Adjust and retest or choose Apply or Discard. Raw measurements stay out of the profile file.

### Checking idle drift

During the two-second idle check, the SDL host includes stick and trigger events that arrive between polls. A brief movement can cause Retest even if the live meters are back at rest. Only poll intervals add to measured drift time. XInput still sees snapshots only. See the [calibration diagnostic](evidence/idle-events.md).

If a saved deadzone falls between whole percentages, the editor preserves it until you make a change. From 31.6%, Left selects 31% and Right selects 32%. Undo restores 31.6%. When the stick needs a larger deadzone, calibration looks for the smallest whole percentage that covers the measured radius, including 95%. See the [fractional deadzone diagnostic](evidence/fractional-deadzones.md).

An ordinary digital tap delivered between samples also interrupts idle sampling. A second button tapped alongside North blocks the calibration preview. Release the buttons and try again.

The [paused menu diagnostic](evidence/paused-menu.md) covers reserved buttons during calibration. Press West alone to start. Select, Start or an extra SDL button such as Guide can block the start or interrupt sampling even when a tap ends before the next poll. If the check shows Retry, release the buttons and press West again. The existing draft stays available.

On Test, release the buttons. Tap the west face button (X on an Xbox pad), then leave both sticks and triggers untouched for two seconds. A steadily held control can look like drift. Repeat the check if unsure. No setting changes automatically.

Use `menu.analogTest()->idle` while Test is open. Show progress from `elapsed` and `duration` during Sampling. ReleaseWest waits for the button to come up. Retry means the measurement was interrupted or invalid. Tap west again to start over. Only display results in Complete. They stay fixed during a subsequent sweep so the player can compare idle and full travel.

Each physical input has a peak, time outside the draft's neutral range, and the relevant `SettingsRow`. Follow that row even when movement and look are swapped.

| Result | Guidance |
| --- | --- |
| Keep | Leave the current setting in place. |
| Increase | Try the suggested percentage on the named row. Repeat the idle check and test full travel before choosing Apply. |
| Retest | Rest the controller on a stable surface and repeat. The signal varied too much or a larger adjustment was needed only briefly. |
| Limit | No available increase covers the sample within the current limits. Retest before considering a different trigger press threshold or another controller. |

Supply actual elapsed poll time while paused. The prototype rejects intervals over 100 ms. South clears measurements, east leaves Test, and an interruption or lost controller clears the test session. A sampled Select+Start during measurement invalidates the run. No keyboard command is involved.

### Previewing calibration changes

1. On Test, show **Preview suggestions** when `menu.analogTest()->canPreview()` is true. At least one control needs an increase. Every other result must be Increase or Keep. A Limit or Retest blocks the whole group.
2. Release the buttons, then tap north alone (Y on an Xbox pad). The draft takes the suggested deadzones and release thresholds as one edit. The meters reset and immediately use the new draft. The `previewed` flag records that a preview occurred during this visit. No press threshold, active setting or save file changes.
3. Repeat the idle check with west and sweep the sticks and triggers. Pause hints still reflect the active profile. South resets measurements without undoing the draft.
4. Return with east. From Test, go down once and confirm Undo to restore the entire draft from just before preview. Undo remembers one edit. A later adjustment replaces that undo point. To save instead, go down three rows from Test and confirm Apply. Discard abandons the whole draft. After Apply, Resume requires a separate confirmation.

### Trigger adjustment

Use left and right on LT Release, LT Press, RT Release and RT Press to adjust by five percentage points. Both triggers start at 55% press and 40% release. A trigger becomes active at or above Press and stays active until below Release. Each release value must be at least 5%, with at least five percentage points between release and press. Press cannot exceed 100%. The editor clamps changes and preserves Undo at the limit. Thresholds stay with the physical trigger if its action changes.

Release all digital buttons to enable Start and Settings on attachment. Stick or trigger drift cannot prevent digital menu navigation. After applying, both triggers must fall below their own release points and both sticks must satisfy their deadzones before Resume is available. The diagnostic monitor always uses default thresholds.

### Storage and rollback

For an offline repeat on EVE, build the Release `host_route_audit` target in both build folders following the [gaming check procedure](MONITOR.md#repeat-offline). Run `powershell -File Native/input/replay_profiles.ps1 -Variant default` and repeat with `-Variant sdl`. For the separate EVE build trees use `eve-default` and `eve-sdl`. The script checks the lock before each native launch and keeps its diagnostic files under a new ignored build directory.

Version 4 adds ToggleWalk and ToggleCrouch (0 Hold, 1 Toggle). Versions 1–3 read as Hold. Version 3 added MoveCurve and LookCurve (0 linear, 1 quadratic, 2 cubic) to the six stick settings, four trigger percentages and 26 named assignments. Versions 1 and 2 load with linear response. Version 1 also uses the original trigger defaults. The next Apply publishes version 4 in a new generation. No device index, identity, original key, Steam command or game progress is stored. Each Apply reserves a new `pad-profile-N` directory, closes `controls.partial`, parses and checks it, then renames it to `controls.txt`. Scanning examines generations in descending numeric order. It skips incomplete or invalid entries and reports how many newer entries it skipped. There is no automatic pruning.

The menu remembers the scan at open and updates it after successful Apply. Before a save, it checks the highest reserved generation, skipped count, verified generation and canonical contents of the verified profile. This also catches a late publication in an already reserved directory. A bare `ControlsMenu(root)` expects an empty directory. Use `openControllerSettings` for saved profiles.

To restore an earlier generation, take `const auto reviewed = scanProfiles(root)` and load the candidate with `loadProfile(root, number)`. If `reviewed.newer` is present, use a compatible build or a separate private profile directory. Otherwise review both copies, then use `saveProfile(root, older.profile, &reviewed)` and `session.setProfile(saved.profile)` on the returned copy. A conflict requires a fresh review. Omitting the scan skips the revision check. Both save paths throw `ProfileUpgradeRequired` when a recognized newer format protects the directory. Never point the profile store at legacy configuration files.
