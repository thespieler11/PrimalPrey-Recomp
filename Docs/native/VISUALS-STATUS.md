# Visual Parity Status (`lane/native-visuals`)

M3/M4 clean-room visual parity modules under `Native/visuals/`.

## Implemented Modules

### `Native/visuals/weather_sky.hpp`
- **Wind state (`WindState`)**: Models `game_wind_dir`, `game_wind_mph`, `game_wind_mps` (`0x005EE910..0x005EE930`, `0x005EEB6C..0x005EEB98`, `0x005F0684..0x005F06A4`) with SI `0.44704` mph-to-m/s conversion and horizontal velocity vector.
- **Weather script parser (`parseWeatherSss`)**: Reuses `pp::sss::parse` to decode `weather.sss` (`0x005F66A0`: `"exec Weather.sss"`), including object inheritance (`WeatherElementRain:WeatherElement`, `WeatherElementSnow:WeatherElement`), thunder cues (`minPrecip:maxPrecip:[sound]`), lightning models, particle rates, drag/fall rates, line head/tail RGB & tint, and loop audio volume floors.
- **Weather simulation (`stepWeatherState`, `triggerLightningFlash`, `eligibleThunderCues`)**: Deterministic precipitation-driven particle count, DirectSound loop volume attenuation (`LoopMinVolume` -> `0` dB), wind drift scaled by `DragFactor`, wet-surface flag, lightning flash decay, and thunder cue eligibility. Verified `.rdata` constant `kStockWeatherMsScale = 1000.0` (`0x005C49D0`, `SWeatherElement::vtable[24]` xref `0x004D9CCA`).
- **Skybox & Time-of-Day (`buildSkyboxFaceNames`, `CloudPlaneState`, `evaluateTimeOfDayLighting`, `evaluateTimeOfDayLightingFromStockFog`, `evaluateSkyboxTod`)**: Reuses `pp::kStockSkyboxFaceSuffixes` (5 faces: `_front`, `_left`, `_back`, `_right`, `_top` at `0x005FEC8C..0x005FECB3`), `pp::kStockFallbackClearColorRgb` (`(100,151,218)` at `0x004F98C3`), `pp::kStockMinutesPerDay` (1440), `pp::kStockConfigDefaultTodGate` (`2` at `0x004803DB`), and `pp::evaluateStockTodFog` (`core/stock_fog.hpp`) to integrate parsed skybox `.stx` `FOG-ColorRGB`, `FOG-WaterRGB`, `FOG-RangeNear`, and `FOG-RangeFar` tags. Records `.rdata` TOD constants `kStockTodQuarterDaySeconds = 21600.0` (`0x005C5240`, xref `0x0050C588`) and `kStockTodInvQuarterDaySeconds = 1.0 / 21600.0` (`0x005C5238`, xref `0x0050C594`). Cloud plane UV scrolling driven by wind vector (`0x005FE698`, `0x005FF898`).
- **Material tag parser (`parseMaterialTagsSss`, `VisualMaterialTags::toDrawState`)**: Parses `todite.sss`, `alpha.sss`, `bark.sss`, `branches.sss`, and `no_fog.sss` tags (`TXT-SortType`, `TXT-RSAlphaBlend/Test/Ref/Func`, `TXT-RSZWrite/ZTest`, `TXT-RSCull`, `TXT-RSFog` defaulting to enabled per `0x00601300`, `TXT-TSColorOp/Arg*`, `GenRGBMIP-0`, `ExternRGBMIP-0`, `ExternAlphaMIP-0`) into `pp::DrawState`.

### `Native/visuals/water_anim.hpp`
- **Water surface & reflections (`WaterSurfaceState`, `applyWaterFogRgb`, `computeFloatingWaterY`)**: Grounded in `GroundTexture-Water1--24-0` (`0x005FE4F4`), `MiscTextures-Water--24-0` (`0x005FB7D0`), `FOG-WaterRGB` (`0x005FEDD8`), `ClipToWater` (`0x005ED7B4`/`0x005FE8F0`), and `core/vegetation.hpp` floating clearance constants (`kVegetationFloatingWaterClearanceRaw = 0.0625f`, `kVegetationFloatingWaterMaxProbeStepRaw = 0.5`). Includes wind/rain-driven UV scroll, ripple phase progression, shoreline foam factor, Schlick-style Fresnel reflection factor, and `applyWaterFogRgb(std::optional<StockRgb8>)` to ingest real skybox `.stx` `FOG-WaterRGB`.
- **SSM clip-timing extraction (`SsmClipTiming`, `extractClipTimings`, `extractSsmClipTimings`, `buildDinoClipTableFromModel`, `buildWeaponClipTableFromModel`)**: Reuses `pp::Model` and `pp::Clip` (`Native/assets.hpp`) to extract exact keyframe counts and summed clip durations from `.ssm` models. Also provides `buildDinoClipTableFromClips` / `buildWeaponClipTableFromClips` for pure unit tests.
- **Dinosaur animation state machine (`DinoAnimMachine`)**: Deterministic Idle/Walk/Run/Roar/Attack/Hurt/Stunned/Sleep/Death state machine with exe string keys (`Animwalk` `0x005F2884`, `Animrun` `0x005F2898`, `Animroar` `0x005F28A0`, `Animstunned` `0x005F28B8`, `Animsleep` `0x005F28DC`), blend weights, looping vs one-shot completion events, terminal Death state, and optional `DinoAnimClipTable` override from parsed `.ssm` files.
- **Weapon animation state machine (`WeaponAnimMachine`)**: Deterministic Idle / `Anim_Open2Load` (`0x005F20FC`) / `Anim_Load` (`0x005F20E4`) / `Anim_Load2Open` (`0x005F210C`) / Fire sequence with reload queueing during fire and optional `WeaponAnimClipTable` override from parsed `.ssm` files.

## Placeholders Pending Original Binary Parity
All marked with `// PLACEHOLDER: pending original binary parity`:
1. Lightning flash decay rate (`kPlaceholderLightningDecayPerSec = 3.5f`) and thunder cooldown (`kPlaceholderThunderCooldownSec = 8.0f`).
2. Cloud plane altitude (`200.0f`) and UV wind scroll factor (`0.0025f`).
3. Time-of-day sun/ambient/clear color curves (`evaluateTimeOfDayLighting`).
4. Water ripple amplitude (`0.04f`), shoreline foam width (`0.5f`), wind scroll scale (`0.04f`), reflectivity (`0.45f`), and default water fog RGB.
5. Dinosaur and weapon animation clip durations and cross-fade blend durations (pending `.ssm` frame-count extraction).

## Verification
- Build `4003`: `Exit=0`, `Elapsed=4.43s` (`PreyVisualParityTests` built cleanly).
- Filtered CTest `4004` (`-Filter visual_parity`): **2/2 passed** (`visual_parity_synthetic` 0.02s, `visual_parity_corpus` 0.03s including real `.sss`, `.ssm`, and `*_top.stx` corpus checks).
- Full CTest `4005`: **81/81 passed (100%)** in `20.02s`.

## Next Steps
1. Wire `DinoAnimClipTable` / `WeaponAnimClipTable` defaults and blend weights from actual `.ssm` clip names observed in the corpus (`corpus/models`).
2. Add multi-slot TOD overlap blending test using real zone `MapBackground00..04` definitions and all 8 stock skybox `*_top.stx` textures.
3. Disassemble cloud plane, skybox, and lightning render/update routines in the original binary to replace remaining placeholder altitude, scroll, and decay constants.
