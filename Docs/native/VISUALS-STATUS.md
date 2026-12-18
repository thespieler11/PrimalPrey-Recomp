# Visual Parity Status (`lane/native-visuals`)

M3/M4 clean-room visual parity modules under `Native/visuals/`.

## Implemented Modules

### `Native/visuals/weather_sky.hpp`
- **Wind state (`WindState`)**: Models `game_wind_dir`, `game_wind_mph`, `game_wind_mps` (`0x005EE910..0x005EE930`, `0x005EEB6C..0x005EEB98`, `0x005F0684..0x005F06A4`) with verified `.rdata` mph-to-m/s conversion constants `kStockWeatherMilesToMeters = 1609.344` (`0x005C4928`, `SWeather::vtable[1]` xref `0x004D7DDC`) and `kStockWeatherSecondsPerHour = 3600.0` (`0x005C4930`, `SWeather::vtable[1]` xref `0x004D7DD6`), yielding exact `0.44704` m/s per mph.
- **Weather script parser (`parseWeatherSss`)**: Reuses `pp::sss::parse` to decode `weather.sss` (`0x005F66A0`: `"exec Weather.sss"`), including object inheritance (`WeatherElementRain:WeatherElement`, `WeatherElementSnow:WeatherElement`), thunder cues (`minPrecip:maxPrecip:[sound]`), lightning models, particle rates, drag/fall rates, line head/tail RGB & tint, and loop audio volume floors.
- **Weather simulation (`stepWeatherState`, `triggerLightningFlash`, `eligibleThunderCues`)**: Deterministic precipitation-driven particle count, DirectSound loop volume attenuation (`LoopMinVolume` -> `0` dB), wind drift scaled by `DragFactor`, wet-surface flag, lightning flash decay, and thunder cue eligibility. Verified `.rdata` constants: `kStockWeatherMsScale = 1000.0` (`0x005C49D0`, `SWeatherElement::vtable[24]` xref `0x004D9CCA`), `kStockWeatherCheckSpecialThreshold = 0.4` (`0x005C1B88`, `SWeather::CheckSpecial` xref `0x004D6F7C`), `kStockWeatherElementMinScale = 4.0f` (`0x005C1F9C`, `SWeatherElement::vtable[24]` xref `0x004D98CD`).
- **Skybox & Time-of-Day (`buildSkyboxFaceNames`, `CloudPlaneState`, `evaluateTimeOfDayLighting`, `evaluateTimeOfDayLightingFromStockFog`, `evaluateSkyboxTod`, `buildStockTodFogEntriesFromSlots`, `SkyTodFrame`, `SkyTodRig`)**: Reuses `pp::kStockSkyboxFaceSuffixes` (5 faces: `_front`, `_left`, `_back`, `_right`, `_top` at `0x005FEC8C..0x005FECB3`), `pp::kStockFallbackClearColorRgb` (`(100,151,218)` at `0x004F98C3`), `pp::kStockMinutesPerDay` (1440), `pp::kStockConfigDefaultTodGate` (`2` at `0x004803DB`), and `pp::evaluateStockTodFog` / `pp::parseZoneTodSlots` (`core/stock_fog.hpp`) to integrate all 8 stock skybox `*_top.stx` `FOG-*` tags with real zone `MapBackground00..04` definitions (including numbered archive stem matching like `0074-day` -> `day`). `SkyTodRig` bundles zone slots, `CloudPlaneState`, and `WeatherSimulationState` into a single `update()` returning `SkyTodFrame`. Records `.rdata` TOD constants `kStockTodQuarterDaySeconds = 21600.0` (`0x005C5240`, xref `0x0050C588`) and `kStockTodInvQuarterDaySeconds = 1.0 / 21600.0` (`0x005C5238`, xref `0x0050C594`), plus celestial loader string `0x006021B4`. Cloud plane UV scrolling driven by wind vector (`0x005FE698`, `0x005FF898`).
- **Material tag parser (`parseMaterialTagsSss`, `VisualMaterialTags::toDrawState`)**: Parses `todite.sss`, `alpha.sss`, `bark.sss`, `branches.sss`, and `no_fog.sss` tags (`TXT-SortType`, `TXT-RSAlphaBlend/Test/Ref/Func`, `TXT-RSZWrite/ZTest`, `TXT-RSCull`, `TXT-RSFog` defaulting to enabled per `0x00601300`, `TXT-TSColorOp/Arg*`, `GenRGBMIP-0`, `ExternRGBMIP-0`, `ExternAlphaMIP-0`) into `pp::DrawState`.

### `Native/visuals/water_anim.hpp`
- **Water surface & reflections (`WaterSurfaceState`, `applyWaterFogRgb`, `applySkyTodFrame`, `computeFloatingWaterY`, `stepEnvironment`)**: Grounded in `GroundTexture-Water1--24-0` (`0x005FE4F4`), `MiscTextures-Water--24-0` (`0x005FB7D0`), `FOG-WaterRGB` (`0x005FEDD8`), `ClipToWater` (`0x005ED7B4`/`0x005FE8F0`), and `core/vegetation.hpp` floating clearance constants. Default `waterFogRgb` set to stock dawn/day/night `FOG-WaterRGB = (19, 17, 35)`; dusk/dusk2 override to `(240, 213, 188)` via `applyWaterFogRgb` / `applySkyTodFrame`. `stepEnvironment` advances `SkyTodRig` and `WaterSurfaceState` together. Includes wind/rain-driven UV scroll, ripple phase progression, shoreline foam factor, and Schlick-style Fresnel reflection factor.
- **SSM clip-timing extraction (`SsmClipTiming`, `extractClipTimings`, `extractSsmClipTimings`, `buildDinoClipTableFromModel`, `buildWeaponClipTableFromModel`)**: Reuses `pp::Model` and `pp::Clip` (`Native/assets.hpp`) to extract exact keyframe counts and summed clip durations from `.ssm` models.
- **Dinosaur animation state machine (`DinoAnimMachine`)**: Deterministic Idle/Walk/Run/Roar/Attack/Hurt/Stunned/Sleep/Death state machine with exe string keys (`Animwalk` `0x005F2884`, `Animrun` `0x005F2898`, `Animroar` `0x005F28A0`, `Animstunned` `0x005F28B8`, `Animsleep` `0x005F28DC`). Default clip durations updated to corpus `.ssm` medians (`gastonia`, `triceratops`, `troodon`, `t_rex`, `utahraptor`): Idle `3.00s`, Walk `1.76s`, Run `0.88s`, Roar `4.00s`, Attack `1.65s`, Stunned `3.00s`, Death `2.80s` (Hurt/Sleep and blend-in durations remain placeholders). Matches **61** dino state clips across 113 corpus `.ssm` files.
- **Weapon animation state machine (`WeaponAnimMachine`)**: Deterministic Idle / `Anim_Open2Load` (`0x005F20FC`, `reload_lower` `0x005F398C`) / `Anim_Load` (`0x005F20E4`) / `Anim_Load2Open` (`0x005F210C`, `reload_raise` `0x005F3894`) / Fire / Raise / Lower sequence with reload queueing during fire, `triggerRaise()`, `triggerLower()`, `isBusy()`, `normalizedTime()`, `completedEventThisStep`, and `reset()`. `defaultWeaponClipDurationSec(state, isItem)` and `defaultWeaponClipTable(isItem)` are grounded in observed `v_*.ssm` medians (14 weapon/item viewmodels): `raise=0.825s`, `lower=0.66s`, `use=0.60s`, `reload_lower=0.715s`, `reload_raise=0.77s`, `ready=8.0s` (guns) / `0.10s` (items); only `Load` (`0.65s`) remains a placeholder because `v_*.ssm` has no standalone load clip. `classifyWeaponClipName` checks `reload_lower`/`reload_raise` before generic `lower`/`raise` and matches stock `v_*.ssm` viewmodel clip names (`ready`, `use`, `reload_lower`, `reload_raise`, `raise`, `lower`, `draw`, `holster`), matching **64** weapon state clips across corpus viewmodels (`v_rifle`, `v_shotgun`, `v_tranquilizer_pistol`, `v_tranquilizer_rifle`, `v_weapon` 6/6; `v_railgun`, `v_shock_rod`, `v_shrink_ray`, `v_sonic_gun`, `v_stasis_gun`, `v_tsu` 4/4; `v_call_box`, `v_dino_bait`, `v_stasis_mine` 3/3; `v_player` 1).
- **Animation playback bridge (`AnimPlaybackBridge`, `AnimPlaybackSnapshot`, `AnimEvent`)**: Lightweight non-owning bridge pairing `DinoAnimMachine` and `WeaponAnimMachine` with a deterministic event log (`StateChanged` / `OneShotCompleted` events tagged with exe string keys and timestamps) ready for `field_session` / renderer polling without coupling to other workers' files.
- **Combined renderer frame snapshot (`WaterFrameSnapshot`, `VisualFrameState`, `VisualRig`)**: Aggregates `SkyTodFrame`, `WaterFrameSnapshot` (via `snapshotWaterSurface`), and `AnimPlaybackSnapshot` via `buildVisualFrameState` for single-call renderer submission. `VisualRig::step` advances `SkyTodRig`, `WaterSurfaceState`, and `AnimPlaybackBridge` in one synchronized call.

## Corpus Verification Data
- **All 8 stock skybox `*_top.stx` textures** contain full `FOG-*` tags:
  - `0059-dawn2_top.stx`: color `(230,245,92)`, near `0`, far `750`, water `(19,17,35)`
  - `0064-dawn_top.stx`: color `(247,215,255)`, near `0`, far `1500`, water `(19,17,35)`
  - `0069-day2_top.stx`: color `(215,179,59)`, near `0`, far `1000`, water `(19,17,35)`
  - `0074-day_top.stx`: color `(188,246,255)`, near `250`, far `2000`, water `(19,17,35)`
  - `0079-dusk2_top.stx`: color `(214,72,26)`, near `0`, far `1000`, water `(240,213,188)`
  - `0084-dusk_top.stx`: color `(255,177,25)`, near `500`, far `2000`, water `(240,213,188)`
  - `0089-night2_top.stx`: color `(8,0,0)`, near `0`, far `250`, water `(19,17,35)`
  - `0094-night_top.stx`: color `(2,0,4)`, near `0`, far `1000`, water `(19,17,35)`
- **Zone TOD slot matching**: `cretaceous13.zon` (5/5 slots matched), `cretaceous24.zon` (5/5 slots matched), `trophy_gallery.ZON` (5/5 slots matched).

## Placeholders Pending Original Binary Parity
All marked with `// PLACEHOLDER: pending original binary parity`:
1. Lightning flash decay rate (`kPlaceholderLightningDecayPerSec = 3.5f`) and thunder cadence (`kPlaceholderThunderCooldownSec = 8.0f`).
2. Cloud plane altitude (`200.0f`) and UV wind scroll factor (`0.0025f`).
3. Time-of-day sun/ambient/clear color curves (`evaluateTimeOfDayLighting`).
4. Water ripple amplitude (`0.04f`), shoreline foam width (`0.5f`), wind scroll scale (`0.04f`), reflectivity (`0.45f`).
5. Dino Hurt/Sleep default durations, dino blend-in durations, and standalone weapon `Anim_Load` default duration (`0.65s`).

## Verification
- Build `4017`: `Exit=0`, `Elapsed=2.95s` (`PreyVisualParityTests` built cleanly).
- Full CTest `4018`: **81/81 passed (100%)** in `20.08s`.
- Previous corpus binary check (`4013`): `total_ssm=113 total_clips=240 total_matched_dino_states=61 total_matched_weapon_states=64`; 8/8 `*_top.stx` skyboxes; 5/5 TOD slots matched on `cretaceous13.zon`, `cretaceous24.zon`, `trophy_gallery.ZON`.

## Next Steps
1. Disassemble cloud plane, skybox, and lightning render/update routines in the original binary (outside `_local_disasm/disasm_gameplay.txt`) to replace remaining placeholder altitude, scroll, and decay constants.
2. Audit `DinoAnimState` blend-in durations and `Hurt`/`Sleep` fallback timings against any remaining dinosaur `.ssm` clips or disassembly references.
3. Add a lightweight `VisualRig` material-tag cache (`todite.sss`, `alpha.sss`, `bark.sss`, `branches.sss`, `no_fog.sss`) mapping script stems to `pp::DrawState`.
