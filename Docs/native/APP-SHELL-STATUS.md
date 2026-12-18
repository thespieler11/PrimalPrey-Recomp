# M5 Playable App Shell Status (`lane/native-app-shell`)

Clean-room native C++17 implementation of the M5 Playable App Shell, Input/Controls/Sensitivity, Display/High-Refresh Timing, Persistent Settings Serialization, Win32 Display Helpers, and Game State Router.

## Owned Files
- `Native/app/game_state_router.hpp` — Top-level state machine (`MainMenu` -> `ContractBriefing` -> `Loading` -> `LiveHunt` -> `PauseMenu` -> `TrophySummary` -> `Exiting`), transition invariants, contract selection, `pp::HuntSummary` snapshot, transition history, deterministic headless stepping, and input-release signaling.
- `Native/app/input_controls.hpp` — Unified action-binding table (keyboard + mouse + gamepad) with conflict-clearing rebind and verbatim `setAll(...)` restore, mouse/stick sensitivity, invert-Y, scope-zoom sensitivity scaling, crouch/sprint toggles (crouch overrides sprint), weapon slots (`1..6` + wrap-around next/prev), equipment/radar/mission toggles, and complete transient input release on pause/focus loss.
- `Native/app/display_timing.hpp` — Display mode (`Windowed`, `BorderlessFullscreen`, `ExclusiveFullscreen`), aspect ratio, horizontal/vertical/zoomed FOV, refresh-rate helpers, fixed-timestep `SimulationClock` accumulator with dt clamping, spiral-of-death cap, high-refresh interpolation alpha (`[0, 1)`) for 60/120/144/240 Hz, pause/focus-loss residual clearing, and scalar/shortest-arc angle interpolation helpers.
- `Native/app/app_shell.hpp` — Cohesive `AppShell` orchestrator wiring `GameStateRouter`, `ControlsState`, `DisplayConfig`, and `SimulationClock` into `advanceFrame(...)`, with lightweight `AppShellDiagnostics` counters and compact single-line `formatDiagnosticsSummary(const AppShellDiagnostics&)`.
- `Native/app/field_session_bridge.hpp` — Headless integration bridge (`toGroundWalkInput`, `toFieldWeaponInput`, `advanceAppShellWithFieldSession`, `advanceAppShellWithZoneWalkSession`) wiring `AppShell` to `pp::GroundWalkState` / `pp::ZoneWalkSession` and `pp::FieldSession` with single-consumption look/edge deltas across multi-step frames, automatic zoom/sensitivity feedback, and `TrophySummary` transition on mission end.
- `Native/app/win32_input.hpp` — Portable Win32 virtual-key and window-message translation (`translateWin32VirtualKey`, `Win32InputAccumulator`) mapping `WM_KEYDOWN`/`WM_KEYUP`/`WM_SYSKEY*`, mouse buttons, `WM_MOUSEWHEEL`, relative `WM_MOUSEMOVE`, raw mouse deltas (`addWin32RawMouseCounts` + `_WIN32`-guarded `handleRawMouseInput` for `WM_INPUT`), and `WM_SETFOCUS`/`WM_KILLFOCUS` into `RawFrameInput`.
- `Native/app/win32_raw_input_reg.hpp` — Portable HID usage/`RAWINPUTDEVICE` flag constants (`win32_raw_input`, `RawMouseRegistrationOptions`, `computeRawMouseFlags`) paired with `_WIN32`-guarded `registerRawMouseDevice` / `unregisterRawMouseDevice`.
- `Native/app/win32_window_pump.hpp` — Minimal `WndProc`-friendly message dispatcher (`Win32WindowPump`, `WindowPumpResult`, `win32_window_msg`) combining `Win32InputAccumulator`, `registerRawMouseDevice`, and `handleRawMouseInput` with portable lifecycle message handling (`WM_CLOSE`, `WM_DESTROY`, `WM_SIZE`, `WM_DISPLAYCHANGE`).
- `Native/app/contract_catalog.hpp` — `Missions.sss` contract catalog parser (`ContractCatalogEntry`, `ContractCatalogOptions`, `MissionTrigger1`, `parseMissionTrigger1`, `buildContractCatalog`, `loadContractCatalogFile`, `findContractById`, `dino_species_mask`, `speciesNameFromMask`, `decodeOtherDinosMask`, `filterContractsBySpecies`, `filterTrophyHunts`) skipping base `Mission` and `RandomMission:Mission` templates by default for deterministic menu -> briefing selection.
- `Native/app/briefing_card.hpp` — UI-agnostic briefing model (`BriefingCard`, `buildBriefingCard`, `formatBriefingCardText`, `formatBriefingTimeLimit`, `joinSpeciesList`) formatting a `ContractCatalogEntry` for `AppState::ContractBriefing`.
- `Native/app/trophy_card.hpp` — UI-agnostic post-hunt trophy summary model (`TrophyCard`, `TrophyObjectiveLine`, `TrophySpeciesLine`, `buildTrophyCard`, `formatTrophyCardText`, `formatElapsedTime`, status/reason/role label helpers) formatting a `pp::HuntSummary` snapshot for `AppState::TrophySummary`.
- `Native/app/menu_nav.hpp` — UI-agnostic keyboard/gamepad/mouse focus-navigation helper (`MenuNavigator`, `MenuNavEdgeTracker`, `MenuNavItem`, `MenuNavInput`, `MenuNavResult`, `defaultMenuItemsForState`) with wrap-around selection skipping disabled items, rising-edge confirm/cancel handling, focus-loss reset, and mouse-hover focus override.
- `Native/app/pause_snapshot.hpp` — UI-agnostic pause-menu summary helper (`PauseSnapshot`, `PauseQuickSettingsDelta`, `buildPauseSnapshot`, `formatPauseSnapshotText`, `applyPauseQuickSettingsDelta`) exposing active contract metadata, elapsed hunt time, display/FOV summary, and bounded quick-delta adjustments for sensitivity, FOV, and toggles.
- `Native/app/shell_controller.hpp` — End-to-end M5 controller (`ShellController`, `ShellControllerStepReport`) wiring `AppShell`, `MenuNavigator`, `MenuNavEdgeTracker`, contract catalog browsing, `BriefingCard`, `PauseSnapshot`, and `TrophyCard` directly to `GameStateRouter` transitions.
- `Native/app/shell_host_entry.hpp` — Portable startup/shutdown sequence helper (`ShellHostSession`, `ShellHostStartupResult`, `initializeShellHost`, `shutdownShellHost`) coordinating CLI parsing, INI load/save, CLI overrides, `Missions.sss` catalog loading, initial contract selection, and `FrameLimiter` configuration.
- `Native/app/settings_menu_model.hpp` — UI-agnostic settings screen model (`SettingsMenuModel`, `SettingsActionRow`, `SettingsRebindSlot`) exposing display mode/resolution/refresh/vsync/`cl_fov`, mouse/scope sensitivity, invert-Y, deadzones, crouch/sprint/`game_autoreload` toggles, and rebindable action rows with working-copy dirty tracking, `apply`, `revert`, and `resetWorkingToDefaults`.
- `Native/app/loading_coordinator.hpp` — Deterministic staged loading helper (`LoadingCoordinator`, `LoadStage`, `LoadCoordinatorStatus`) tracking `ZoneGeometry` -> `CatalogAssets` -> `SessionEntities` -> `Finalize` progress (`[0, 1]`), surfacing load failures back to `ContractBriefing`, and advancing `Loading -> LiveHunt` via `ShellController::syncAfterExternalTransition()`.
- `Native/app/shell_cli_args.hpp` — Portable command-line parser (`ShellCliArgs`, `parseShellCliArgs`, `applyCliOverrides`, `formatShellCliUsage`) supporting `--flag value` and `--flag=value` syntax for resolution, refresh rate, display mode, vsync, fps cap, FOV, settings INI path, contract ID, SSS path, and headless flag.
- `Native/app/frame_limiter.hpp` — Portable high-refresh frame pacing helper (`FrameLimiter`, `FrameLimiterConfig`, `FramePaceDecision`) computing hybrid sleep/spin budgets decoupled from OS sleep calls and honoring `vsync` / uncapped / `DisplayConfig::refreshHz`.
- `Native/app/headless_shell_runner.hpp` — Scripted headless driver (`HeadlessScenarioConfig`, `HeadlessScenarioResult`, `runHeadlessShellScenario`) executing `MainMenu -> ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> LiveHunt -> TrophySummary` against a `ContractCatalogEntry` and `AppSettings` round-trip.
- `Native/app/app_settings.hpp` — Human-readable INI-style persistent settings serialization (`AppSettings`, `captureSettings`, `applySettings`, `serializeAppSettings`, `parseAppSettings`, `saveAppSettingsFile`, `loadAppSettingsFile`) with bounds sanitization and named enum mapping for display, sensitivity, and all 23 action bindings (preserving intentional shared menu/gameplay bindings via `ActionBindingTable::setAll`).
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
- Build `5151` (`Run-AppShell.ps1 -Action build -Num 5151`): `Exit=0`, `5.99s`
- Full CTest `5152` (`Run-AppShell.ps1 -Action test -Num 5152`): `Exit=0`, `81/81` tests passed (`100%`, `19.82s` elapsed / `19.76s` CTest), including:
  - `app_shell_synthetic`: Passed
  - `app_shell_corpus`: Passed

## Next 3 Steps
1. Wire `SettingsMenuModel` and `LoadingCoordinator` into `ShellController` directly (or add a thin `ShellSessionDriver` helper) so opening/editing/applying settings and staged loading work seamlessly from a single frame loop.
2. Add a `Native/app/app_shell_win32_host.hpp` portable Win32 loop contract combining `Win32WindowPump`, `FrameLimiter`, `ShellHostSession`, and `LoadingCoordinator` (with `_WIN32`-guarded `PeekMessage`/sleep wrapper).
3. Add a `app_shell_smoke` CLI/host scenario covering settings-menu edit -> apply -> INI persist -> restart -> reload round-trip plus simulated load failure retry.
