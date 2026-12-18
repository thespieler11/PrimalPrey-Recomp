# M5 Menus, Contracts, Trophy Room & Sandbox Saves Status

Lane: `lane/native-menus-saves`  
Workspace: `H:\PP-lanes\native-menus-saves`

## Owned Files
- `Native/profile/sandbox_io.hpp` — strictly sandboxed filesystem root (`SandboxRoot` with trailing-slash/mixed-slash normalization before AppData/GameVault checks), component/episode basename validators (rejecting Windows forbidden filename chars `<>"|?*` and reserved device names `CON`/`PRN`/`AUX`/`NUL`/`COM1`–`9`/`LPT1`–`9`), atomic text file writer, script writers (`serializeSaveScript` rejecting `\r`/`\n`/`\0` in comments, keys, commands, and unquoted args; `upsertSetRecord` rejecting whitespace/control chars in keys; `upsertSetRecord`/`upsertSetInt` updating the last matching duplicate key to match `getLastSetValue`/`getLastSetInt`), episode marker writer (`serializeEpisodeMarker`), trophy writer (`serializeTrophyObserved`), `GameConfig` (all verified cvars: `last_hunter`, `cl_hud`, `cl_ammostring`, `cl_huddepth`, `cl_showwind`, `cl_scopeindex`, `cl_fov`, `game_autoreload`), and `SandboxProfileStore`.
- `Native/profile/profile_adapter.hpp` — adapter wiring `pp::ui::HunterProfileState` / `CareerFlow` <-> `SandboxProfileStore` (`saveProfileState` saturating `credits`/`total_earned` via `clampToInt32` and pruning stale `trophy_<i>` entries when trophy count shrinks, `loadProfileState` with empty `hunter_name` fallback and `trophy_count` bounded to `prefs->entries.size()` to prevent OOM/hang on corrupted saves, `loadLastHunterProfile`, `saveEpisodeProgress`, `finishHuntAndSave`, `toObservedTrophy`, `toSettingsSnapshot`, `applySettingsSnapshot`).
- `Native/ui/career_flow.hpp` — screen/career flow state machine (`CareerFlow`), `CareerCatalog` (constructed from `Missions.sss`, `Projectiles.sss`, `Equip.sss`, and optional `Dino.cat`; formats `timeOfDay` as zero-padded `HH:MM` when `timeofday` is set; sums trigger pay in `int64_t` with clamping to `int32_t`), `HunterProfileState`, `EpisodeRank` progression (`clamp`, `advance`, `unlockEpisode`, `unlockNextEpisode`, `availableContracts`, gated `selectContract`; `selectProfile` clamps out-of-range ranks to `[1..4, 1..3]`), store purchase/episode gating (rejects negative prices), loadout equip/unequip, `HuntBriefingData`, `PostHuntOutcome` (`finishHunt` saturates `credits`/`totalEarned` at `INT64_MAX` and skips empty-species trophies to match `parseTrophyEntry`), and Trophy Room records.
- `Native/ui/session_bridge.hpp` — thin M6 launch bridge (`HuntLaunchDescriptor`, `CareerSessionBridge::buildDescriptor`) packaging `HuntBriefingData`, optional `ContractEntry` (falling back `contractObjectName`, `contractDisplayName`, `zoneName`, and `timeOfDay` when empty, plus bare `contractDisplayName` -> `contractObjectName` fallback when `contract == nullptr`), and optional `SettingsSnapshot` without touching `Native/core/*` session headers; `isValid()` rejects whitespace-only required fields.
- `Native/ui/store_assets.hpp` — read-only `Dino.cat` store asset reference validator (`StoreAssetCheck`, `StoreAssetReport`, `okCount`, `summaryLine`, `validateStoreItemAssets`, `validateStoreAssets`) checking `ssmSource`/`ssmName` with case-insensitive slash, whitespace-trimming, spaced `ssm:` prefix normalization, trailing-slash empty-basename guarding, and whitespace-only reference rejection.
- `Native/ui/trophy_room.hpp` — Trophy Room display & sign metadata (`TrophyRoomSign`, `TrophyRoomInfoCard`, `TrophyRoomGallery`, `TrophySortOrder`, `sortOrderName`, `nextSortOrder`) with `ssm:trophy_sign_` asset keys, `Trophy-` actor names, per-species personal best tracking, `sortedSigns`, `personalBests`, `filter`, `findByActor` and `heaviestForSpecies` (non-allocating case-insensitive `iequalsAscii` so `noexcept` is accurate), `buildInfoCard` (falling back to `"Unknown"` when species is empty so titles have no leading space), `buildInfoCardByActor`, and `exportInfoText` (`screens.scr:trophyroominfo` / `0x005FAFB4`).
- `Native/ui/dinopedia.hpp` — Dinopedia species card builder (`StatRange8`, `DinopediaCard`, `DinopediaCatalog`) parsing `Dinosaurs.sss` with cycle-safe `object Name:Parent` inheritance, multi-level `Carnivore` ancestor detection, empty-name skipping (including excluding empty names from parent lookup), `int32_t`/finite bounds checks in `getInt` and `ColonPair` `herdsize` parsing, strict `StatRange8::parse` bounds/arity checks (rejecting empty/whitespace/overflow/>8 tokens), and strict `herdsize` pair parsing.
- `Native/ui/screen_models.hpp` — renderer-agnostic screen view-model layer (`ScreenAction`, `ScreenRow`, `ScreenViewModel`, `SettingsSnapshot`) for `MainMenu`, `ProfileSelect`, `ContractSelect` (falls back to `objectName` when `displayName` is empty), `LoadoutStore` (with optional `const StoreAssetReport*` diagnostics), `HuntBriefing` (falls back to `"Hunt Briefing"` when `contractDisplayName` is empty and omits empty `Zone:` lines), `PostHuntSummary` (omits blank `Mission:` line when `missionObjectName` is empty and defaults empty trophy species/sex to `"Unknown"`/`"unknown"`), `TrophyRoom` (with sort/filter actions, `"Unknown"` fallback title, omitted dangling `" - "` when `missionLabel` is empty, and `"Showing: N"` summary line when a species filter is active), `Dinopedia` (with `filter_carnivore`, `filter_herbivore`, `clear_diet_filter` actions), and `Settings`.
- `Native/ui/menu_controller.hpp` — stateful action dispatcher (`MenuController`) wiring `ScreenAction` ids into `CareerFlow` + `SandboxProfileStore`, including two-step hunter delete confirmation (`deletehunterconfirm` / `screens.scr:confirmdeletehunter`), episode-gated contract selection, purchase/equip persistence, hunt completion saving, Trophy Room sorting/filtering + `inspectTrophyActor`, Dinopedia diet filter state/actions, `resetFilters()` and `cancelDeleteHunter()` (without misleading `noexcept`, since `recordTrace` appends to a `std::vector` and status strings allocate), optional `ScreenFlowTrace` recording hook (via internal `recordTrace()` covering both `dispatchAction` and direct calls to `createHunter`, `selectHunter`, `requestDeleteHunter`, `cancelDeleteHunter`, `confirmDeleteHunter`, `selectContract`, `resetFilters`, `saveSettings`, `purchaseItemAndSave`, `equipWeaponAndSave`, `equipEquipmentAndSave`, and `completeHuntAndSave` without double-recording), `buildLaunchDescriptor()`, optional `StoreAssetReport` forwarding, and settings load/save.
- `Native/ui/flow_trace.hpp` — deterministic in-memory action/transition transcript recorder (`ScreenFlowTraceEntry`, `ScreenFlowTrace`) with `record()`, `failureCount()`, `formatTranscript()` (escaping `\r`/`\n`/`\t`/`\0` and remaining ASCII control bytes `< 0x20` / `0x7F` as `\xHH` to preserve one line per entry while keeping printable ASCII and backslashes intact), and `clear()` for UI frontend integration tests.
- `Native/tests/menus_saves_tests.cpp` — `menus_saves_synthetic` and `menus_saves_corpus` test suite.
- `Native/CMakeLists.txt` — minimal append registering `PreyMenusSavesTests`, `menus_saves_synthetic`, and `menus_saves_corpus`.

## Binary / String Citations (`_local_disasm/strings_gameplay.txt`)
Source: `original-1.0.0.1.bin` (`SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`)
- `0x005F0269` — `layout s screen:mainmenu mainmenu.scr` (`ScreenId::MainMenu`)
- `0x005EE308` / `0x005F8900` — `create_hunter` / `screens.scr:createhunter` (`ScreenId::ProfileSelect`)
- `0x005EE2E8` / `0x005F6158` — `mission_select` / `screens.scr:choosemission` (`ScreenId::ContractSelect`)
- `0x005F5EE4` — `gameinfo screens.scr:missionstartdialog` (`ScreenId::HuntBriefing`)
- `0x005EE318` / `0x005F5FD4` — `loading_screen` / `screens.scr:loadingscreen` (`ScreenId::Loading`)
- `0x005F543C` / `0x005F1250` — `screens.scr:missioncompletedialog` / `windialog` (`ScreenId::PostHuntSummary`)
- `0x005F5564` / `0x005FC524` / `0x005FAFB4` — `session init trophy_gallery 1` / `STrophyRoom::STrophyRoom` / `screens.scr:trophyroominfo` (`ScreenId::TrophyRoom`)
- `0x005FC67C` / `0x005FC690` / `0x005F2758` — `ssm:trophy_sign_` / `TrophyActors` / `Trophy-` (`TrophyRoomGallery`)
- `0x005F5B50` / `0x005F5B74` / `0x005F5B88` / `0x005F5BA8` — Trophy model/sign log strings
- `0x005F65A8` / `0x005FC5C0` / `0x005FC708` — `.?AVSTrophyRoomSign@@` / `.?AVTrophyMaker@Trophy@@` / `STrophyRoomSign.cpp`
- `0x005EE348` / `0x005FC6C4` / `0x005F7BF0` — `dinopedia_screen` / `screens.scr:dinopedia` / `.?AVSLayoutDinopedia@@` (`ScreenId::Dinopedia` / `DinopediaCatalog`)
- `0x005EE338` / `0x005F04D4` — `credit_screen` / `screens.scr:credits` (`ScreenId::Credits`)
- `0x005F11EC` / `0x005F1200` — `deletehunterconfirm` / `layout h create_hunter screens.scr:confirmdeletehunter` (`MenuController` two-step delete confirmation)
- `0x005F4EA0` — `last_hunter` (`config.cfg`)
- `0x005EEBE8` — `game_autoreload` (`config.cfg`)
- `0x005EECFC` / `0x005EED28` / `0x005EED4C` / `0x005EEE04` / `0x005EEE38` / `0x005EEE5C` — `cl_hud`, `cl_ammostring`, `cl_huddepth`, `cl_showwind`, `cl_scopeindex`, `cl_fov`
- `0x005EE714` — `Total money earned to date: $`
- `0x005EE8E8` — `will cost %d Credits.`
- `0x005EE974` — `Prize money: `

## Sandbox Safety Guarantees
- `SandboxRoot::fromPath` requires an explicit absolute caller-supplied path.
- Rejects empty paths, relative paths, filesystem roots, `..` traversal segments, literal `%APPDATA%`/`%LOCALAPPDATA%`, resolved `%APPDATA%`/`%LOCALAPPDATA%`, `/AppData/`, and `GameVault` paths.
- Child lookups verify single-component names and `weakly_canonical` containment inside the sandbox root.
- Atomic writes stage to a `.tmp` sibling inside the sandbox root before renaming.

## Placeholders Pending `PrimalPrey.exe` Parity
- Exact 5-letter ASCII token encoding per episode in `ep*.dat`.
- Exact meaning of `header[0..2]` and `rowValues[0..8]` columns and multi-trophy packing in `trophies.txt`.
- Exact `DinoPrefs.txt` key names for career credits/inventory/trophy serialization.
- Exact starting credits value for a newly created hunter profile.

## Verification
- Build `5262`: `PreyMenusSavesTests.exe` and all targets compiled and linked cleanly (`Exit=0`, `4.37s`). (Build `5261` caught `findEquipment` / `requestDeleteHunter(name)` signatures in the new corpus multi-hunter test.)
- Filtered CTest run `5263` (`-Filter menus_saves`): **2/2 passed** (`menus_saves_corpus` 0.23 sec, `menus_saves_synthetic` 0.25 sec, total 0.28 sec).
- Full CTest run `5264`: **81/81 passed (100%)** (`18.89 sec`).
- Earlier runs: `5256`/`5257`/`5258`; `5242`/`5243`/`5244`; `5231`/`5232`/`5233`; `5221`/`5222`/`5223`/`5224`/`5225`; `5211`/`5212`/`5213`; `5201`/`5202`/`5203`; `5191`/`5192`/`5193`; `5181`/`5182`/`5183`; `5174`/`5175`/`5176`; `5162`/`5163`/`5164`; `5151`/`5152`/`5153`; `5141`/`5142`/`5143`/`5144`; `5131`/`5132`/`5133`; `5122`/`5123`/`5124`; `5120`/`5121` (caught `save_settings(TraceHunter)` transcript payload format in new corpus assertion); `5114` build, `5115` filtered test, `5116` full CTest; `5111`/`5112` (caught `continue` vs `contracts` action name in new test); `5101` build, `5102` filtered test, `5103` full CTest; `5091` build, `5092` filtered test, `5093` full CTest; `5083` build, `5084` filtered test, `5085` full CTest; `5070` build, `5071` filtered test, `5072` full CTest; `5051` build, `5052` filtered test, `5053` full CTest; `5041`/`5042`/`5043` builds, `5044` filtered test, `5045` full CTest (73/73 C++ tests passed); `5031`/`5032`/`5034` builds, `5033` filtered test, `5035` full CTest.
