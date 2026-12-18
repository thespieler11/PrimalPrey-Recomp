# M5 Playable App Shell Status (`lane/native-app-shell`)

Clean-room native C++17 implementation of the M5 Playable App Shell, Input/Controls/Sensitivity, Display/High-Refresh Timing, Persistent Settings Serialization, Win32 Display Helpers, and Game State Router.

## Owned Files
- `Native/app/game_state_router.hpp` — Top-level state machine (`MainMenu` -> `ContractBriefing` -> `Loading` -> `LiveHunt` -> `PauseMenu` -> `TrophySummary` -> `Exiting`), transition invariants, contract selection, `pp::HuntSummary` snapshot, transition history, deterministic headless stepping, and input-release signaling.
- `Native/app/input_controls.hpp` — Unified action-binding table (keyboard + mouse + gamepad) with conflict-clearing rebind, mouse/stick sensitivity, invert-Y, scope-zoom sensitivity scaling, crouch/sprint toggles (crouch overrides sprint), weapon slots (`1..6` + wrap-around next/prev), equipment/radar/mission toggles, and complete transient input release on pause/focus loss.
- `Native/app/display_timing.hpp` — Display mode (`Windowed`, `BorderlessFullscreen`, `ExclusiveFullscreen`), aspect ratio, horizontal/vertical/zoomed FOV, refresh-rate helpers, fixed-timestep `SimulationClock` accumulator with dt clamping, spiral-of-death cap, high-refresh interpolation alpha (`[0, 1)`) for 60/120/144/240 Hz, pause/focus-loss residual clearing, and scalar/shortest-arc angle interpolation helpers.
- `Native/app/app_shell.hpp` — Cohesive `AppShell` orchestrator wiring `GameStateRouter`, `ControlsState`, `DisplayConfig`, and `SimulationClock` into `advanceFrame(...)`, with lightweight `AppShellDiagnostics` frame-pacing, dropped-time, pause-transition, and focus-loss counters.
- `Native/app/field_session_bridge.hpp` — Headless integration bridge (`toGroundWalkInput`, `toFieldWeaponInput`, `advanceAppShellWithFieldSession`) wiring `AppShell` to `pp::GroundWalkState` and `pp::FieldSession` with single-consumption look/edge deltas across multi-step frames, automatic zoom/sensitivity feedback, and `TrophySummary` transition on mission end.
- `Native/app/app_settings.hpp` — Human-readable INI-style persistent settings serialization (`AppSettings`, `captureSettings`, `applySettings`, `serializeAppSettings`, `parseAppSettings`, `saveAppSettingsFile`, `loadAppSettingsFile`) with bounds sanitization and named enum mapping for display, sensitivity, and all 23 action bindings.
- `Native/app/win32_display.hpp` — Portable display-mode deduplication, closest-mode matching, and window-rect placement helpers (`DisplayModeDesc`, `RectPx`, `computeWindowRect`, `dedupeDisplayModes`, `chooseClosestDisplayMode`), paired with `_WIN32`-guarded `enumerateDisplayModes`, `queryMonitorRects`, `windowStyleForDisplayMode`, and `applyWindowDisplayMode`.
- `Native/tests/app_shell_tests.cpp` — Synthetic (`app_shell_synthetic`) and `Missions.sss` corpus (`app_shell_corpus`) test suite covering router invariants, bindings/sensitivity, high-refresh clock, `AppShell` orchestration, settings round-trip & sanitization, and display helpers.
- `Native/CMakeLists.txt` — Appended registration block for `PreyAppShellTests`.

## Original Binary References (`_local_disasm/strings_gameplay.txt`, SHA-256 `4FE6AEB8...B6278`)
- `0x005F0269`: `layout s screen:mainmenu mainmenu.scr` (`AppState::MainMenu` -> `"screen:mainmenu"`)
- `0x005F14E0`: `layout s gameinfo screens.scr:missiondialog` (`AppState::ContractBriefing` -> `"gameinfo:missiondialog"`)
- `0x005F5FD4`: `layout s screen:loading_screen screens.scr:loadingscreen` (`AppState::Loading` -> `"screen:loading_screen"`)
- `0x005F108C`: `layout s gameinfo screens.scr:trophydialog` (`AppState::TrophySummary` -> `"gameinfo:trophydialog"`)
- `0x005F0574`: `quickexitmenu` (`AppState::Exiting` -> `"quickexitmenu"`)
- `0x005EEE5C`: `cl_fov` (`DisplayConfig::verticalFovDegrees`, serialized key `cl_fov`)
- `0x005EEE38`: `cl_scopeindex`
- `0x005EEBE8`: `game_autoreload` (`SensitivitySettings::autoReload`, serialized key `game_autoreload`)
- `0x005EE790`: `[SAppLayoutItemRender::Render] Changing ViewPort... Rect: %d %d %d %d : FOV: %.1f OldWFOV: %.1f Near: %.1f Far: %.1f`

## Placeholders Pending Original Binary Parity
All default player sensitivity values, deadzones, binding layouts, resolution/FOV/clip defaults, and native `PauseMenu`/`LiveHunt` layout tag names are marked with `// PLACEHOLDER: pending original binary parity`.

## Verification Runs
- Build `5107` (`Run-AppShell.ps1 -Action build -Num 5107`): `Exit=0`, `3.05s` (earlier `5106` failed on `FieldMissionConfig::targetCount`/`rewardPerTarget` in the new test; updated to `FieldObjectiveSpec` in `app_shell_tests.cpp`)
- Full CTest `5108` (`Run-AppShell.ps1 -Action test -Num 5108`): `Exit=0`, `81/81` tests passed (`100%`, `21.23s`), including:
  - `app_shell_synthetic`: Passed (`0.03s`)
  - `app_shell_corpus`: Passed (`0.01s`)

## Next 3 Steps
1. Extend `field_session_bridge.hpp` with an optional `pp::ZoneWalkSession` overload and a `Missions.sss` corpus test driving `advanceAppShellWithFieldSession`.
2. Add Win32 window-message translation helpers (`WM_KEYDOWN`/`WM_MOUSEMOVE`/`WM_KILLFOCUS`/mouse-wheel) mapping into `RawFrameInput` under `_WIN32` in `Native/app/`.
3. Add a compact `formatDiagnosticsSummary(const AppShellDiagnostics&)` helper for HUD/debug overlay reporting without touching `Native/hud/*`.
