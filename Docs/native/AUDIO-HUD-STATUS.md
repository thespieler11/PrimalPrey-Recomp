# M5 Audio & HUD Status (`lane/native-audio-hud`)

## Scope & Ownership
Disjoint M5 lane covering `Native/audio/*`, `Native/hud/*`, `Native/tests/audio_hud_tests.cpp`, minimal registration in `Native/CMakeLists.txt`, and this status document. No core simulation (`ground_walk.hpp`, `zone_walk.hpp`, `field_weapon.hpp`, `wildlife.hpp`, `field_session.hpp`, `field_runtime.hpp`), `Native/ui/*`, `Native/profile/*`, or `Docs/native/PARITY.md` edits.

## Implemented (Turn 1)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`)
- **Corpus WAV Validator & PCM Bank (`pp::audio::AudioBank`)**: Reuses `pp::Wave` and `pp::decodeWave` from `PreyCore` to validate and decode flat directories of mono PCM16 and MS ADPCM `.wav` files, collecting format counts, decoded frames, trimmed ADPCM excess frames, and per-category counts.
- **DirectSound Millibel Conversion**: `millibelsToLinear` / `linearToMillibels` matching `DSOUND.dll` (VA `0x005EC552`) and `weather.sss` `LoopMinVolume` (`-10000` mB = silence, `-2000` mB = `0.1`, `0` mB = full volume).
- **Cue / Sound Table (`pp::audio::AudioCueTable`)**: Classifies corpus WAV stems into `WeaponFire`, `WeaponReload`, `WeaponNoAmmo`, `FootstepDirt`, `FootstepWater`, `DinoVocal`, `DinoPain`, `DinoDeath`, `AmbientLoop`, `WeatherThunder`, and `UiClick`, with deterministic round-robin variant cycling.
- **3D Spatial Attenuation & Stereo Panning (`computeSpatialGains`)**: Inverse-distance clamped rolloff faded smoothly to zero at `maxDistance` with constant-power stereo pan from `dot(toSource, listener.right)`. Marked `// PLACEHOLDER: pending PrimalPrey.exe parity` for exact `SDXSound` (`005C7B24`) / `SSoundEmitter` (`005C7C68`) curve coefficients.
- **Platform Backend Interface (`IAudioBackend`)**:
  - `NullAudioBackend` (headless no-op).
  - `SoftwareAudioMixer`: deterministic 32-voice stereo float32/int16 mixer with linear resampling (e.g. 22,050 Hz → 44,100 Hz), looping, per-voice 3D gain/pan updates, master gain, and clamping.

### 2. HUD (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`)
- **Crosshair Blend Modes (`parseCrosshairBlendMode`)**: Parses `Object Tags` from `crosshair.sss` (`DstColor`/`SrcColor` → `Modulate2X`), `crosshair_add.sss` (`One`/`One` → `Additive`), and `crosshair_multiply.sss` (`Zero`/`SrcColor` → `Multiply`).
- **Reticle Layout (`computeReticleLayout`)**: Supports `Default`, `Indicator`, `Scope`, and `Binoculars` modes and `Neutral`/`Green`/`Red` colors matching strings at VAs `0x005F043C`, `0x005F1B2C`, `0x005F1B74`, `0x005F1BA4`, `0x005F1D68`, `0x005F1D74`, `0x005F1D80`, and `SDECrosshair` (`005C1B30`).
- **Compass / Radar / Tracker Projection (`projectRadarBlip`)**: `+Z = North (0°)`, `+X = East (90°)` clockwise bearing math, radar disc normalization with edge clamping, and compass strip FOV projection using `hud_compass` and `tsu_blip_*` STX stems.
- **Weapon / Ammo / Equipment / Vitals / Wind / Scent Layout (`computeHudLayout`)**: Headless sprite and text command generation honoring `cl_hud` (`0x005EECFC`), `cl_ammostring` (`0x005EED28`), `cl_showwind` (`0x005EEE04`), `game_wind_dir` / `game_wind_mph` / `game_wind_mps`, `hud_bar_*`, `hud_icon_*`, `cover_scent`, and `hud_icon_0`..`hud_icon_9` digit sprite layout (`layoutNumericDigits`) plus `BitmapFontMetrics`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- `audio_hud_synthetic`: millibels, 3D spatial attenuation/panning, `SoftwareAudioMixer` resampling/looping/determinism, `AudioCueTable` round-robin, `NullAudioBackend`, `crosshair*.sss` blend parsing, reticle layout, compass bearing/radar projection, full HUD layout, `cl_hud=0`, and digit sprite layout.
- `audio_hud_corpus`: validates all 118 corpus `.wav` files (106 ADPCM + 12 PCM, 48,012 trimmed frames), parses corpus `crosshair.sss` / `crosshair_add.sss` / `crosshair_multiply.sss`, and checks presence of 31 required HUD/reticle/compass/digit STX stems in `verify-1215/stx`.

## Verification
- Build `2005` (`Run-AudioHud.ps1 -Action build -Num 2005`): built `PreyAudioHudTests.exe` (Release x64) cleanly with zero compiler errors.
- Filtered CTest `2006` (`-Filter audio_hud`): `2/2` passed in `0.09 sec` (`audio_hud_synthetic` 0.02s, `audio_hud_corpus` 0.05s — 118/118 WAVs validated, 106 ADPCM + 12 PCM, 48,012 trimmed frames, `crosshair*.sss` blend modes verified, 31/31 required STX stems present).
- Full CTest `2007` (no filter, 81 tests): `73/73` C++ tests passed (`90%` overall, `20.37 sec`). The 8 failures (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) are Python oracle scripts failing due to missing `capstone`/`pefile` packages in Python 3.12 (`ModuleNotFoundError`), unrelated to M5 Audio & HUD.
- Note: `Run-AudioHud.ps1` reports a blank `$exit` under PowerShell 5.1 (`Exit=`) and throws `failed ` even when CMake/CTest complete cleanly; actual outputs were verified from `*-x64-test.out` logs.

## Implemented (Turn 2)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- **Disassembly-grounded `SSound` / `SDinoSound` constants** (from `_local_disasm/floats_and_tables.txt`):
  - `kSoundCreate3DBufferRange400 = 400.0f` (`0x005C1634`, xref `0x004C5A0C` `SSound::Create3DBuffer`).
  - `kSoundMaxDistance10000 = 10000.0f` (`0x005C1F78` / `0x005C45B8`, xrefs `0x004C4AD2`, `0x004C4B02` `SSound::Create3DBuffer`, `0x004C0127` `SDinoSound`, `0x004C1A1C` `SSound::RegisterSound`, `0x004C28D5` `SSound::Stop`).
  - `kSoundDistanceEpsilon001 = 0.001f` (`0x005C1FC0`, xref `0x004C0271` `SDinoSound::vtable[0]`).
  - Exact 3D rolloff curve instruction pairing remains marked `// PLACEHOLDER: pending PrimalPrey.exe parity`.
- **Optional WASAPI Backend (`pp::audio::WasapiAudioBackend`) & Factory (`createAudioBackend`)**:
  - Behind compile-time flag `PP_AUDIO_ENABLE_WASAPI` (default `0` for headless CTest).
  - Stub mode returns `false` from `initialize()` with a clear status message; `_WIN32` + `PP_AUDIO_ENABLE_WASAPI=1` probes the default COM/WASAPI render endpoint and delegates mixing to `SoftwareAudioMixer`.

### 2. HUD (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`)
- **`SDECrosshair` (`005C1B30`) Disassembly Model**:
  - `kSdeCrosshairModelScale = 16.0f` (`0x41800000` at `0x0043FBF2` in `SDECrosshair::vtable[1]` `0x0043FB67`).
  - `crosshairShowsWeapon(binocularActive, scopeActive)` matching `SDECrosshair::vtable[2]` (`0x00441116`, `showweapon` string `0x005F1D90`, flags `+0xb4` / `+0xb0`).
  - `computeCrosshairBarSegments(normalizedValue, alternatePalette)` modeling the 10-segment bar (`bar_right_10` `0x005F1BDC`, `bar_right_20` `0x005F1BEC`, ...) with exact thresholds `0.1..0.9` from `SDECrosshair::vtable[4]` (`0x0044010A`, VAs `0x005C1710`, `0x005C10B0`, `0x005C16F8`, `0x005C1B88`, `0x005C18F0`, `0x005C1B80`, `0x005C1A28`, `0x005C1B78`, `0x005C1738`) and `+0xb8` palette shift.
- **Radar / TSU Disc Widget (`computeRadarDiscLayout`)**:
  - Emits layered `tsu`, `tsu_map`, `tsu_compass`, `tsu_beam` (additive), `tsu_blip_player`, and projected `tsu_blip_*` markers inside the disc radius. Wired into `computeHudLayout` via `HudConfig::showRadarDisc` (default `true`).
- **STX Metadata & Digit Font Metrics (`HudSpriteCatalog`)**:
  - Uses `pp::StexTexture` directly to scan `verify-1215/stx`, strip numeric `NNNN-` prefixes, record `width`/`height`/`regionCount`/`hasAlphaMask`, and derive `BitmapFontMetrics` from `hud_icon_0..9`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic coverage for `SSound`/`SDinoSound` constants, `createAudioBackend`, `WasapiAudioBackend` stub, `SDECrosshair` 10-segment bar & `showweapon` rule, radar disc layers, and `HudSpriteCatalog` stem normalization + font derivation.
- Expanded `audio_hud_corpus` to load all 303 STX textures via `pp::StexTexture`, validating 35/35 required HUD/reticle/radar/digit stems and printing authentic dimensions (`digit=64x64`, `tsu=256x256`, `compass=256x256`, `reticle=256x256`).

## Implemented (Turn 3)

### 1. Audio (`Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- **Event-Driven WASAPI Shared-Mode Render Pump (`PP_AUDIO_ENABLE_WASAPI`)**:
  - Added full `IAudioClient` / `IAudioRenderClient` shared-mode initialization (20 ms buffer, `AUDCLNT_STREAMFLAGS_EVENTCALLBACK`, `CreateEventW`, `WAVE_FORMAT_IEEE_FLOAT` / `WAVE_FORMAT_EXTENSIBLE` float32 and PCM16 mix-format handling, silence pre-fill).
  - Added dedicated `renderThread_` looping on `WaitForSingleObject`, mixing stereo float32 frames via `SoftwareAudioMixer::mixFloat` under `mixerMutex_`, and clean COM teardown on `shutdown()`.
  - Exposed `renderPumpActive()` and `bufferFrameCount()`; headless default (`PP_AUDIO_ENABLE_WASAPI=0`) keeps stub behavior cleanly.

### 2. HUD (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`)
- **`screens.scr` Anchor Regions (`HudScreenAnchors`, `computeHudScreenAnchors`)**:
  - Grounded in `PrimalPrey.exe` `strings_gameplay.txt`: `hudweapon` (`0x005F1030`, `0x005F10E4`), `hudcallbox` (`0x005F18E4`, `0x005F1A00`), and `hudtime` (`0x005F5418`, `0x005F563C`, `0x005F6098`). Exact pixel offsets marked `// PLACEHOLDER: pending PrimalPrey.exe parity`.
  - Added `HudSnapshot::callboxActive`, `callboxText`, `showHudTime`, and `missionTimeSeconds`; `computeHudLayout` now populates `layout.anchors` and emits `hud_callbox_bg`, `hud_callbox_text`, and formatted `hud_time` (`MM:SS`).

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Verified `WasapiAudioBackend` stub reports `!renderPumpActive()` and `bufferFrameCount() == 0`, and `shutdown()` is safe when uninitialized.
- Verified `computeHudScreenAnchors` stays in-bounds and non-overlapping across `640x480`, `1024x768`, and `1280x720`, and verified `hud_callbox_bg`, `hud_callbox_text`, and `hud_time` (`02:05`).
- Added corpus verification for `tsu.sss` (`AlphaBlend`).

## Verification (Latest)
- Build `2020` (`Run-AudioHud.ps1 -Action build -Num 2020`): `PreyAudioHudTests.exe` (Release x64) built with 0 errors and 0 warnings.
- Filtered CTest `2021` (`-Filter audio_hud`): `2/2` passed in `0.11 sec` (`audio_hud_synthetic` 0.01s, `audio_hud_corpus` 0.09s).
- Direct corpus output:
  - `AUDIO_CORPUS files=118 failed=0 adpcm=106 pcm=12 decoded=13685288 trimmed=48012`
  - `CROSSHAIR_SSS_CORPUS ok` (includes `tsu.sss == AlphaBlend`)
  - `HUD_STX_CORPUS catalog=303 required=35 missing=0 digit=64x64 tsu=256x256 compass=256x256 reticle=256x256`
- Full CTest `2022` (no filter, 81 tests): `73/73` C++ tests passed (`90%` overall, `19.55 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5 Audio & HUD.
- Note: `Run-AudioHud.ps1` reports a blank `$exit` under PowerShell 5.1 (`Exit=`) and throws `failed ` even when CMake/CTest complete cleanly; actual outputs were verified from `*-x64-test.out` logs.

## Implemented (Turn 4)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`)
- **Live-Playback Cue Integration Helpers (`CuePlayResult`, `playCueAt`, `playCategoryAt`)**:
  - `playCueAt(backend, bank, cues, cueId, listener, params)` resolves the next deterministic round-robin WAV variant from `AudioCueTable`, looks up the decoded `AudioClip` in `AudioBank`, computes spatial attenuation/panning gains via `computeSpatialGains`, updates the backend listener, and starts playback on any `IAudioBackend`.
  - `playCategoryAt(backend, bank, category, variantIndex, listener, params)` plays a deterministic category variant directly from `AudioBank`.
  - Returns `{VoiceHandle handle, std::string stem, SpatialGainResult gains}` with `ok()` helper.

### 2. Build / WASAPI Verification (`Native/CMakeLists.txt`)
- Added `option(PREY_AUDIO_ENABLE_WASAPI "Enable Windows WASAPI shared-mode audio backend" OFF)`. When enabled on Windows, `PreyAudioHudTests` compiles with `PP_AUDIO_ENABLE_WASAPI=1` and links `ole32 uuid`.
- Added `PreyAudioWasapiCheck` static library target on Windows (`BUILD_TESTING=ON`) that always compiles `audio/audio_mixer.cpp` and `audio/wasapi_backend.cpp` with `PP_AUDIO_ENABLE_WASAPI=1` under MSVC so the live COM/event-driven render pump is verified on every build without changing the headless CTest default.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic checks for `playCueAt` (distinct round-robin variants, listener spatial gains, missing cue handling, active voice count, hard-right panned `mixFloat` output) and `playCategoryAt` (deterministic category variant selection).

- **Note**: Earlier verification runs `2031`–`2033` are superseded by `2044`–`2046` below.

## Implemented (Turn 5)

### 1. HUD-to-Audio Event Bridge (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- **`computeListenerFromHud(snapshot, eyeHeight)`**: Builds `ListenerState` from `HudSnapshot` using the same world compass convention as `hud_layout.hpp` (`+Z = North (0°)`, `+X = East (90°)`, clockwise).
- **`HudAudioDispatcher`**: Stateful edge-detector diffing consecutive `HudSnapshot` frames plus explicit `HudAudioTriggers` (`dryFireAttempt`, `footstep`, `footstepInWater`) to emit deterministic `HudAudioEvent` items:
  - Weapon fire (same slot, not previously reloading, `ammoInMag` decremented) → `WeaponFire`.
  - Reload start edge (`false → true`) → `WeaponReload`.
  - Callbox activation edge (`false → true`) → `UiClick`.
  - Explicit `dryFireAttempt` → `WeaponNoAmmo`.
  - Explicit `footstep` → `FootstepWater` / `FootstepDirt`.
  - `dispatch()` resolves via `playCueAt()` and falls back cleanly to `playCategoryAt()` if a cue id is not bound in `AudioCueTable`.

### 2. WASAPI Full Link/Smoke Test (`Native/CMakeLists.txt`, `Native/tests/audio_hud_tests.cpp`)
- Added `PreyAudioWasapiSmoke` executable on Windows linked against `PreyAudioWasapiCheck` (`PP_AUDIO_ENABLE_WASAPI=1`, `ole32 uuid`), compiled from `tests/audio_hud_tests.cpp` with `PP_AUDIO_WASAPI_SMOKE_ONLY=1`.
- Registered `audio_hud_wasapi_smoke` in CTest (runs without opening an audio device by default, catching COM/GUID link errors such as `IsEqualGUID` / `KSDATAFORMAT_SUBTYPE_IEEE_FLOAT` on every build/test pass; supports `--probe` for manual interactive device checks).
- Added `audio/hud_audio_bridge.cpp` to `PreyAudioHudTests` and added `testHudAudioBridge()` to `audio_hud_synthetic`.

## Implemented (Turn 8 — Binoc Telemetry, `showweapon` Gate, Area Limitations & Crosshair Bar)

### 1. HUD (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`)
- **`HudScreenAnchors::binocInfo` & `binocHighRes`**: Added anchor matching `PrimalPrey.exe` `strings_gameplay.txt` (`layout s binocinfo screens.scr:hiresbinoc` `0x005F16B8`, `layout s binocinfo screens.scr:lowresbinoc` `0x005F16E4`, `layout h binocinfo` `0x005F16A4`/`0x005F1710`). Provisional threshold `viewportW >= 800.0f` and pixel dimensions marked `// PLACEHOLDER: pending PrimalPrey.exe parity`.
- **`SDECrosshair` `showweapon` Gating**: Wired `crosshairShowsWeapon(binocularActive, scopeActive)` (`0x00441116`, `showweapon` `0x005F1D90`) into `computeHudLayout()` to hide `hud_ammo_icon`, `hud_ammo_digit_*`, and `hud_ammo_text` in `ReticleMode::Binoculars` and `ReticleMode::Scope`.
- **10-Segment Crosshair Bar Emission**: Added `HudSnapshot::crosshairBarValue` (optional `[0..1]`, `< 0` hidden), `crosshairBarAlternatePalette`, and `HudLayout::crosshairBar`. When enabled, `computeHudLayout()` populates all 10 `bar_right_10..100` segments and emits `hud_crosshair_bar_right_*` sprite commands.
- **Binocular Target Telemetry (`BinocTargetReadout`)**: When active, emits `hud_binoc_bg` anchored to `layout.anchors.binocInfo`, `hud_binoc_target`, and `hud_binoc_range` (`%.0fm  %.0f DEG  %.1fx`).
- **Area Limitations Readout (`AreaLimitations`)**: Formats and emits `hud_area_limits` using the authentic `PrimalPrey.exe` string `"Area Limitations: Vision:%.0f%% Scent:%.0f%% Sound:%.0f%%"` (VA `0x005F331C`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `audio_hud_synthetic` to verify `binocInfo` bounds/non-overlap across `640x480`, `1024x768`, and `1280x720`, `binocHighRes` threshold selection, `showweapon` hiding ammo/weapon HUD in both `Binoculars` and `Scope` modes, 10-segment `hud_crosshair_bar_right_*` emission, `binocTarget` readout, and `areaLimitations` exact format string.

### 3. Verification
- Build `2070` (`Run-AudioHud.ps1 -Action build`): `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) built with 0 errors and 0 warnings.
- Filtered CTest `2071` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.12 sec`).
- Full CTest `2072` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `20.97 sec`). The 8 failures are Python oracle scripts failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.

## Implemented (Turn 7 — `script_audio`)

### 1. SSS Script Audio Manifest & Cue Binder (`Native/audio/script_audio.hpp`, `Native/audio/script_audio.cpp`)
- Added `EquipAudioEntry` (`Sound_Use` `0x005F2064`/`0x005F6F00`, `Sound_NoAmmo` `0x005F2070`), `DinoAudioEntry` (`DeathDropSoundDelay` `0x005F29FC`, `FootSound00`/`FootSound%02d` `0x005F2AC0`/`0x005F2AD8`, `SplashSound00`/`SplashSound%02d` `0x005F2AE8`/`0x005F2B04`, and normalized `*Sound*` groups), and `ScriptAudioConfig`.
- Added `parseEquipAudio` and `parseDinoAudio` with `"Child:Parent"` SSS inheritance chains and bare WAV stem support (e.g. `Dinosaurs.sss` `"As-footstep-small01"`).
- Added `bindScriptAudioCues(AudioCueTable&, const ScriptAudioConfig&)` registering deterministic `equip:<name>:use|noammo` and `dino:<name>:foot|splash|<group>` cues, plus `findMissingScriptAudioStems(cfg, bank)` for corpus validation.

### 2. Build & Tests (`Native/CMakeLists.txt`, `Native/tests/audio_hud_tests.cpp`)
- Added `audio/script_audio.cpp` to `PreyAudioHudTests`.
- Added `testScriptAudio()` to `audio_hud_synthetic` verifying inheritance, bare/prefixed refs, `"none"` filtering, round-robin cue binding, and missing-stem reporting.
- Added `SCRIPT_AUDIO_CORPUS` validation in `audio_hud_corpus` asserting non-empty cue bindings and zero missing WAV stems against the 118-WAV `AudioBank`.
- Verified corpus result: `SCRIPT_AUDIO_CORPUS equip=0 dinos=12 cues=72 refs=10 missing=0` (`Equip.sss` in the verify corpus has no `Sound_Use`/`Sound_NoAmmo` entries; parser remains covered synthetically).

### 3. Verification
- Build `2060` + `2063` (`Run-AudioHud.ps1 -Action build`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly with 0 errors and 0 warnings.
- Filtered CTest `2061` + `2064` (`-Filter audio_hud`): `3/3` passed (`100%`).
- Full CTest `2062` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.61 sec`). The 8 failures are Python oracle scripts failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.


## Implemented (Turn 6)

### 1. Weather Audio Parser & Controller (`Native/audio/weather_audio.hpp`, `Native/audio/weather_audio.cpp`)
- Parses `weather.sss` `Weather` (`Thunder00`, `Thunder01`, ... formatted as `"min:max:[Category:stem]"`) and `WeatherElement*` objects with inheritance (`WeatherElementRain:WeatherElement`, `WeatherElementSnow:WeatherElement`).
- Extracts `LoopSound` (`"Ambient:rain"` -> `"rain"`), `LoopMinVolume` (`-10000` mB default, `-2000` mB for rain), `MinElements`, `MaxElements`, `HasThunder`, `IsWet`, and `VoiceClass`.
- Adds `computeWeatherLoopMillibels` / `computeWeatherLoopGain` matching the `weather.sss` contract (`LoopMinVolume` at 0 elements, `0` mB at `maxElements`, converted via `millibelsToLinear`).
- Adds `WeatherAudioController` managing a looping ambient weather bed voice (`IAudioBackend` + optional `SoftwareAudioMixer*` for live `updateVoiceParams` volume fading) and deterministic round-robin thunder one-shots gated by precipitation level.
- Registered `audio/weather_audio.cpp` in `Native/CMakeLists.txt` (`PreyAudioHudTests`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testWeatherAudio()` to `audio_hud_synthetic` covering `extractSoundStem`, `parseWeatherAudioConfig` inheritance/defaults, millibel/linear interpolation, `WeatherAudioController` live volume fade on `SoftwareAudioMixer`, `stopLoop()`, and `triggerThunder()` precipitation gating & round-robin cycling.
- Added `weather.sss` corpus validation to `audio_hud_corpus` cross-checking `WeatherElementRain` (`rain.wav`), `WeatherElementSnow`, and all `ThunderXX` entries (`thunder01.wav`, `thunder02.wav`) against the loaded 118-WAV `AudioBank`.

## Verification (Latest)
- Build `2051` (`Run-AudioHud.ps1 -Action build -Num 2051`): built `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) with 0 errors and 0 warnings (after hoisting `AudioBank bank;` scope in `runCorpusTests` following `2050`).
- Filtered CTest `2052` (`-Filter audio_hud`): `3/3` passed in `0.12 sec` (`audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.09s).
- Full CTest `2053` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.41 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5 Audio & HUD.
- Note: `Run-AudioHud.ps1` reports a blank `$exit` under PowerShell 5.1 (`Exit=`) and throws `failed ` even when CMake/CTest complete cleanly; actual outputs were verified from command output.

## Implemented (Turn 9)

### 1. Projectile Collision Audio Parser & Cue Binder (`Native/audio/script_audio.hpp`, `Native/audio/script_audio.cpp`)
- Added `ProjectileCollisionAudio` and `parseProjectileCollisionAudio(const pp::sss::Document&)` to parse `Projectiles.sss` collision schemes (`ProjectileCollision`, `ProjBullet`, `ProjArrow`) with parent inheritance and material-tagged `Sound*` entries (e.g. `"dirt:[Projectile:ps-bhit-dirt01]"`).
- Added `ScriptAudioConfig::projectileCollisions`, `findProjectileCollision`, `allProjectileStems`, `bindProjectileCollisionCues` (`proj:<scheme>:<material>` round-robin bindings), and `findMissingProjectileStems`.
- Kept `allReferencedStems()` / `findMissingScriptAudioStems()` scoped to `Equip.sss` + `Dinosaurs.sss` so the 118-WAV corpus check remains at 0 missing while reporting legacy omitted `ps-*` projectile impact WAVs separately.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic coverage for `parseProjectileCollisionAudio` inheritance, empty `[]` filtering, `findProjectileCollision`, `bindProjectileCollisionCues` wrapping, and `findMissingProjectileStems`.
- Added `PROJECTILE_AUDIO_CORPUS` validation in `audio_hud_corpus` asserting `ProjBullet` (6 materials), `ProjArrow` (6 materials), and 22 bound impact cue entries.

### 3. Verification (Turn 9)
- Build `2080` (`Run-AudioHud.ps1 -Action build -Num 2080`): built `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) cleanly in `2.89s` with 0 errors and 0 warnings.
- Filtered CTest `2081` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.12 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.10s).
- Full CTest `2082` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.72 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.

## Implemented (Turn 10 — `sound_scene`)

### 1. Sound Scene Routing, Area Limitations Scaling & Delayed Cue Queue (`Native/audio/sound_scene.hpp`, `Native/audio/sound_scene.cpp`)
- Added `DinoCueKind` (`Foot`, `Splash`, `Vocal`, `Pain`, `Death`) and `playDinoCue()` resolving `dino:<lower_name>:<group>` cues registered by `bindScriptAudioCues()` with clean fallback to `AudioCueCategory` (`FootstepDirt`, `FootstepWater`, `DinoVocal`, `DinoPain`, `DinoDeath`).
- Added `playProjectileImpact()` resolving `proj:<lower_scheme>:<lower_material>` with fallback to `proj:<lower_scheme>:default`.
- Added `applyAreaSoundLimitation()` scaling `SpatialSoundParams::baseGain` by `AreaLimitations::soundPct` (`0..100%`, matching `PrimalPrey.exe` VA `0x005F331C`: `"Area Limitations: Vision:%.0f%% Scent:%.0f%% Sound:%.0f%%"`). Marked `// PLACEHOLDER: pending PrimalPrey.exe parity` for exact engine attenuation mapping.
- Added deterministic `ScheduledSoundQueue` (`schedule()`, `scheduleDinoDeathDrop()`, `tick()`) supporting `Dinosaurs.sss` `DeathDropSoundDelay` (VA `0x005F29FC`).

### 2. Build & Tests (`Native/CMakeLists.txt`, `Native/tests/audio_hud_tests.cpp`)
- Registered `audio/sound_scene.cpp` in `PreyAudioHudTests`.
- Added `testSoundScene()` to `audio_hud_synthetic` verifying `AreaLimitations` scaling/clamping, `playDinoCue` case-insensitive lookup & category fallback, `playProjectileImpact` material/default fallback, and `ScheduledSoundQueue` delayed death-drop firing.
- Added `SOUND_SCENE_CORPUS` validation in `audio_hud_corpus` asserting `playDinoCue(T-Rex, Foot)` (`as-footstep-big01`) and `ScheduledSoundQueue` death-drop (`dyno-death-drop`) against the 118-WAV `AudioBank` + `Dinosaurs.sss`.

### 3. Verification (Turn 10)
- Build `2091` (`Run-AudioHud.ps1 -Action build -Num 2091`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly in `2.2s` with 0 errors and 0 warnings (after adding `using namespace pp::audio;` in the corpus block following `2090`).
- Filtered CTest `2092` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.12 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.10s).
- Full CTest `2093` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `20.25 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.
- Direct corpus output: `SOUND_SCENE_CORPUS step=as-footstep-big01 deathdrop=dyno-death-drop`, `AUDIO_HUD_TESTS passed`.

## Implemented (Turn 11)

### 1. Unified Audio Coordinator (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `pp::audio::SoundRuntime` integrating `AudioBank`, `AudioCueTable`, `HudAudioDispatcher`, `WeatherAudioController`, `ScheduledSoundQueue`, and `AreaLimitations` (`VA 0x005F331C`) sound scaling behind one deterministic frame-update interface:
  - `loadCorpus(audioDir, scriptsDir, errors)`: loads WAV corpus, populates default cues, parses `weather.sss`, `Equip.sss`, `Dinosaurs.sss`, and `Projectiles.sss`, and binds script/projectile cues.
  - `update(snapshot, dtSec, triggers, eyeHeight)`: syncs listener from `HudSnapshot`, caches `AreaLimitations`, dispatches HUD edge/action events with `soundPct` scaling, and ticks delayed one-shots.
  - Convenience helpers `setWeather()`, `updateWeatherIntensity()`, `stopWeather()`, `triggerThunder()`, `playDinoCueAt()`, `playProjectileImpactAt()`, `scheduleDinoDeathDrop()`, and `SoundRuntimeStats` telemetry.

### 2. Wind Conversion Constants & Cardinal Helper (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`)
- Grounded `mpsToMph()` in exact `SWeather::vtable[1]` constants from `_local_disasm/floats_and_tables.txt`:
  - `kSecondsPerHour = 3600.0` (`VA 0x005C4930`, xref `0x004D7DD6`).
  - `kMetersPerMile = 1609.344` (`VA 0x005C4928`, xref `0x004D7DDC`).
- Added `mphToMps()` inverse helper and `windDirectionCardinal(deg)` 8-point compass helper (`N`, `NE`, `E`, `SE`, `S`, `SW`, `W`, `NW`).

### 3. Build & Tests (`Native/CMakeLists.txt`, `Native/tests/audio_hud_tests.cpp`)
- Registered `audio/sound_runtime.cpp` in `PreyAudioHudTests`.
- Added `testSoundRuntimeAndWindConstants()` to `audio_hud_synthetic` verifying exact `SWeather` wind constants, round-trip `mpsToMph`/`mphToMps`, 8-point cardinal wraparound, `SoundRuntime` listener sync, `AreaLimitations` gain scaling on weapon fire and dino cues, projectile impact lookup, delayed death-drop scheduling, `SoundRuntimeStats`, and `reset()`.
- Added `SOUND_RUNTIME_CORPUS` smoke test in `audio_hud_corpus` driving a full corpus frame (`loadCorpus`, footstep, shot, rain weather loop, thunder, and scheduled `TRex` death-drop).

### 4. Verification (Turn 11)
- Build `2097` (`Run-AudioHud.ps1 -Action build -Num 2097`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly in `2.24s` with 0 errors and 0 warnings (after fixing `using namespace pp::audio;` in the corpus block following `2094`, and tightening two `AreaLimitations` gain assertions following `2096`).
- Filtered CTest `2098` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.05s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.13s).
- Full CTest `2099` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `20.28 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.
- Direct corpus output: `SOUND_RUNTIME_CORPUS wavs=118 script_cues=72 proj_cues=22 hud_ev=2 sched_ev=1 thunder=1`, `AUDIO_HUD_TESTS passed`.

## Implemented (Turn 12)

### 1. Positioned Map Emitters & Sound Diagnostics (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `pp::audio::AmbientEmitter` corresponding to `SSoundEmitter` (`0x005C7C68`) and `"ambisounds"` (`VA 0x005F36BC`), with runtime tracking for `activeVoice`, `cooldownSec`, `playCount`, and `lastGains`.
- Added emitter lifecycle methods on `SoundRuntime`: `addEmitter()`, `removeEmitter()`, `setEmitterActive()`, `stopAllEmitters()`, `clearEmitters()`, `findEmitter()`, and `emitters()`.
- Wired `updateEmitters()` into `SoundRuntime::update(snapshot, dtSec, triggers, eyeHeight, mixer)` with `maxDistance` range culling, `AreaLimitations` `soundPct` scaling, looping start/stop + optional live `SoftwareAudioMixer::updateVoiceParams()`, and periodic one-shot firing (`intervalSec > 0`).
- Added `SoundRuntimeStats::emitterPlays` and `activeEmitters`, and cleared emitters on `SoundRuntime::reset()`.
- Added diagnostic formatters matching `PrimalPrey.exe` console strings:
  - `formatSoundStatus()` (`" SHOW - Shows info about current sound buffers"`, `VA 0x005F07AC`).
  - `formatSoundEmitters()` (`" SHOWEMITTER - Shows info about sounds positioned on the map"`, `VA 0x005F07DB`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testSoundEmittersAndDiagnostics()` to `audio_hud_synthetic` verifying empty-id rejection, range culling, `AreaLimitations` scaling, looping start/live-update voice preservation/deactivation, periodic one-shot cooldown firing, `formatSoundStatus()`, `formatSoundEmitters()`, `removeEmitter()`, and `reset()`.
- Extended `SOUND_RUNTIME_CORPUS` in `audio_hud_corpus` with a corpus `rain` ambient emitter and diagnostic string checks.

### 3. Verification (Turn 12)
- Build `2104` (`Run-AudioHud.ps1 -Action build -Num 2104`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly in `2.29s` with 0 errors and 0 warnings (after fixing `snap1` -> `s1` in `SOUND_RUNTIME_CORPUS` after `2101`, and updating `activeEmitters` assertion to account for the unmixed bird one-shot after `2103`).
- Filtered CTest `2105` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.19 sec`: `audio_hud_synthetic` 0.04s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.15s).
- Full CTest `2106` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.75 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.

## Implemented (Turn 13)

### 1. `screens.scr` Layout State Machine, Gameinfo Dialogs & TSU Key Legend (`Native/hud/hud_screens.hpp`, `Native/hud/hud_screens.cpp`)
- Added `pp::hud::ScreenLayoutSlot`, `screenSlotDescriptor()`, `screenSlotLayer()`, `screenSlotTarget()`, and `findScreenSlot()` grounded in `PrimalPrey.exe` `strings_gameplay.txt`:
  - `HudWeapon` (`0x005F1030`, `0x005F10E4`), `HudCallbox` (`0x005F18E4`, `0x005F1A00`), `HudTime` (`0x005F5418`, `0x005F563C`, `0x005F6098`),
  - `BinocInfoHiRes` (`0x005F16B8`), `BinocInfoLowRes` (`0x005F16E4`),
  - `MissionDialog` (`0x005F14E0`, `0x005F150C`), `MissionStartDialog` (`0x005F5EE4`), `MissionCompleteDialog` (`0x005F543C`),
  - `WinDialog` (`0x005F1250`, `0x005FC414`), `TrophyDialog` (`0x005F108C`, `0x005F10B8`), `DescribeDino` (`0x005FB014`, `0x005FB040`, `0x005FB06C`, `0x005FB3F8`).
- Added `formatLayoutCommand()` / `parseLayoutCommand()` supporting `layout s`, `layout h` (with optional target), and modal `layout sm` (`0x005F7888`).
- Added `HudScreenState` enforcing single active slot per layer, modal tracking, `setBinocVisible(visible, viewportW)` hi/low-res selection, and bounded command log history.
- Added `wrapHudText()` (driven by `BitmapFontMetrics::measureTextWidth`), `buildGameInfoPanel()` (centered backdrop/header/title/wrapped body/stats/footer; exact padding marked `// PLACEHOLDER: pending PrimalPrey.exe parity`), `computeTsuKeyLegend()` (using `0191-tsu_key.stx` and `TSUBlips-tsu_blip_dino--24-0` `VA 0x005F2534`), and stable back-to-front `sortHudSpritesByLayer()`.
- Registered `hud/hud_screens.cpp` in `PreyAudioHudTests` in `Native/CMakeLists.txt`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testHudScreensAndDialogs()` to `audio_hud_synthetic` covering command formatting/parsing, per-layer exclusivity, modal flag, binoc hi/low-res selection, bounded command log, word wrapping, `buildGameInfoPanel`, `computeTsuKeyLegend`, and `sortHudSpritesByLayer`.
- Added `"tsu_key"` to the required STX stem corpus check in `audio_hud_corpus`.

### 3. Verification (Turn 13)
- Build `2110` (`Run-AudioHud.ps1 -Action build -Num 2110`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly in `3.95s` with 0 errors and 0 warnings.
- Filtered CTest `2111` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.14s).
- Full CTest `2112` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `20.53 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.

## Implemented (Turn 14)

### 1. Optics Overlay & Console State (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Added `pp::hud::OpticsMode` (`None`, `Binoculars`, `NightVisionBinocs`, `Scope`), `opticsModeName()`, and `pp::hud::OpticsState` grounded in `PrimalPrey.exe` `strings_gameplay.txt` and `floats_and_tables.txt`:
  - `kBinocMaxRangeMeters = 10240.0f` (`0x005C19C8`, xref `0x0043BB4D` `SDEBinoc::vtable[4]`).
  - `kBinocZoomStepRef = 10.0f` (`0x005C0FBC`, xref `0x0045F1DB` `SDEBinoc::vtable[6]`).
  - `kBinocOverlayAlphaScale = 0.85f` (`0x005C1A20`, xref `0x0043C987` `SDEBinoc::vtable[0]`).
  - `kBinocContrastScale = 0.7` (`0x005C1A28`, xref `0x0043C933` `SDEBinoc::vtable[0]`).
  - `kBinocDefaultZoom = 2.0` (`0x005C1A30`, xref `0x0043C917` `SDEBinoc::vtable[0]`).
  - `kBinocUnitScale = 1.0f` (`0x005C0EE8`, xref `0x0043BF0E` `SDEBinoc::vtable[8]`).
  - STX overlay stems `"binoculars"` (`0174-binoculars.stx`) and `"scope"` (`0179-scope.stx`).
  - Console command parsing (`executeConsoleCommand`) for `setbinoc` (`0x005F1DA8`), `setscope` (`0x005F1DC8`), `setscopefov` (`0x005F1D9C`), `usebinoculars` (`0x005EF608`), `usescope` (`0x005F39CC`), and `cl_scopeindex` (`0x005EEE38`).
- Added `syncScreenState(HudScreenState&, viewportW)` coordinating `binocinfo` hi/low-res selection and `HudWeapon` hiding via `crosshairShowsWeapon()`.
- Added `applyToSnapshot(HudSnapshot&)` and `buildOverlayLayout(viewportW, viewportH, font)` emitting `binoculars`/`scope` overlay sprites (green Multiply tint for `NightVisionBinocs`) and zoom/target/range/bearing telemetry anchored to `binocInfo`. Default FOV values (`65.0f`/`32.5f`) and line spacing marked `// PLACEHOLDER: pending PrimalPrey.exe parity`.
- Registered `hud/hud_optics.cpp` in `PreyAudioHudTests` in `Native/CMakeLists.txt`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testHudOptics()` to `audio_hud_synthetic` verifying `SDEBinoc` constants, `setbinoc`/`nightvision`/`usebinoculars`, `syncScreenState` hi/low-res + `HudWeapon` hiding, `NightVisionBinocs` overlay & telemetry lines, `cl_scopeindex`, `setscope`, `setscopefov` clamping, `applyToSnapshot`, and `scope` overlay stem.
- Added `"binoculars"` and `"scope"` to the required STX stem corpus check in `audio_hud_corpus`.

### 3. Verification (Turn 14)
- Build `2120` (`Run-AudioHud.ps1 -Action build -Num 2120`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly in `3.85s` with 0 errors and 0 warnings.
- Filtered CTest `2121` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.18 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.15s).
- Full CTest `2122` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `20.10 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.

## Implemented (Turn 15)

### 1. Bitmap Font Atlas & Text Box Layout (`Native/hud/hud_font.hpp`, `Native/hud/hud_font.cpp`)
- Added `pp::hud::BitmapFontAtlas`, `GlyphMetrics`, `TextBoxStyle`, `WrappedTextLine`, `TextBoxLayout`, `TextAlignH`, and `TextAlignV` grounded in `PrimalPrey.exe` `strings_gameplay.txt` and `floats_and_tables.txt`:
  - `kFontLargeName = "f_16"` (`"font:f_16"` VAs `0x005F8B4C`, `0x005F8B60`).
  - `kFontSmallName = "f_11"` (`"Font:f_11"` VAs `0x005F94AC..0x005F99F0`).
  - `"Before the call to SetGlobalFont"` (`0x005F5530`), `SFont` RTTI (`0x005F6CC8`).
  - `kSFontScaleFactor = 0.7` (`0x005C1A28`, xref `0x0058012A` `SFont::vtable[40]`, `vt=0x005C7530`).
- Implemented per-glyph metric overrides with fallback `BitmapFontMetrics`, multi-line measurement (`measureTextWidth`), explicit newline + word-boundary wrapping with overlong word force-breaking (`wrapLines`), horizontal/vertical alignment and vertical clipping (`layoutTextBox`), sprite-backed character layout (`layoutSpriteTextBox`), and authentic digit atlas population from `HudSpriteCatalog` (`populateDigitsFromCatalog` using `hud_icon_0..9`). Default glyph pixel sizes marked `// PLACEHOLDER: pending PrimalPrey.exe parity`.
- Registered `hud/hud_font.cpp` in `PreyAudioHudTests` in `Native/CMakeLists.txt`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testHudFontAtlas()` to `audio_hud_synthetic` covering `SFont` constants, large/small presets, per-glyph overrides, word wrapping, overlong word force-breaking, centering + vertical clipping, and right-aligned sprite-backed digit layout from a synthetic `HudSpriteCatalog`.
- Extended `audio_hud_corpus` to populate a `BitmapFontAtlas` from the real `hud_icon_0..9` STX corpus textures and lay out sprite commands for `"204"`.

### 3. Verification (Turn 15)
- Build `2130` (`Run-AudioHud.ps1 -Action build -Num 2130`): `PreyAudioWasapiSmoke.exe` and `PreyAudioHudTests.exe` (Release x64) built cleanly in `4.08s` with 0 errors and 0 warnings.
- Filtered CTest `2131` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.15s).
- Full CTest `2132` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.81 sec`). The 8 failures are Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`), unrelated to M5.

## Open / Next Steps
1. Disassemble `SSound::Create3DBuffer` (`0x004C4A82`) / `SDinoSound::vtable[0]` (once added to `_local_disasm`) to replace the placeholder 3D attenuation/rolloff curve with exact `PrimalPrey.exe` parity.
2. Add optional interactive `--probe` verification of `PreyAudioWasapiSmoke` on a host with an active render endpoint to validate real-time WASAPI event pump output.
3. Add extracted `f_16`/`f_11` glyph width tables and `screens.scr` exact anchor offsets once extracted to replace remaining `// PLACEHOLDER: pending PrimalPrey.exe parity` layout metrics.


## Implemented (Turn 16)

### 1. HUD (`Native/hud/hud_callbox.hpp`, `Native/hud/hud_callbox.cpp`)
- **`SDECallBox` / `SCallBox` State Machine, Audio-Event Queue, & HUD Layout**:
  - Grounded in `PrimalPrey.exe` (SHA-256 `4FE6AEB8...B6278`) `strings_gameplay.txt`:
    - `.?AVSDECallBox@@` (`0x005F1730`), `.?AVSCallBox@@` (`0x005F1A38`)
    - `"callbox-changecall-switch"` (`0x005F178C`), `"callbox-loop"` (`0x005F17B4`), `"-roar"` (`0x005F19A0`)
    - `"SDECallBox::Init : stand animation not found"` (`0x005F17F4`), `"SDECallBox::Init : call animation not found"` (`0x005F1840`)
    - `"Normal_dinosaurs"` (`0x005F1898`, `0x005F19E4`), `"Quetzalcoatlus"` (`0x005F19D4`)
    - `"layout s hudcallbox screens.scr:hudcallbox"` (`0x005F18E4`), `"layout h hudcallbox screens.scr:hudcallbox"` (`0x005F1A00`)
  - Implemented `CallBoxState` with `Inactive` / `Idle` (`stand`) / `Calling` (`call`) phases, target selection/cycling (`selectIndex`, `selectByName`, `cycleNext`, `cyclePrev`), queued audio events (`Switch`, `LoopStart`, `LoopStop`, `Roar`) keeping `hud/` free of `audio/` header dependencies, `HudScreenState::HudCallbox` visibility syncing, `HudSnapshot` sync (`applyToSnapshot`), `buildLayout()` anchored to `anchors.hudCallbox`, and console helper `executeCommand("callbox ...")`.
  - Default lure range (`150.0f`) and call duration (`4.0s`) marked `// PLACEHOLDER: pending PrimalPrey.exe parity`.
- `Native/CMakeLists.txt`: registered `hud/hud_callbox.cpp` in `PreyAudioHudTests`.
- `Native/tests/audio_hud_tests.cpp`: added `testHudCallBox()` to `audio_hud_synthetic` and extended `audio_hud_corpus` to verify `callbox-changecall-switch`, `callbox-loop`, and all 9 default `As-<Name>-roar` WAVs exist in the 118-file corpus.

## Verification (Turn 16)
- Build `2141` (`Run-AudioHud.ps1 -Action build -Num 2141`): built `PreyAudioHudTests.exe` (Release x64) cleanly in `1.67s` with 0 errors and 0 warnings.
- Filtered CTest `2142` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.15s).
- Full CTest `2143` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `21.23 sec`). The 8 failures are unrelated Python oracle scripts failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`).

## Implemented (Turn 17)

### 1. CallBox Audio Bridge (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `pp::audio::dispatchCallBoxEvents()` bridging `pp::hud::CallBoxAudioEvent` (`Switch`, `LoopStart`, `LoopStop`, `Roar`) directly into `IAudioBackend` / `AudioBank` / `AudioCueTable` with cue-then-stem fallback (and `UiClick` fallback for `Switch`).
- Tracks the active looping voice handle so `LoopStop` (and repeated `LoopStart`) cleanly stops the prior callbox loop voice without leaking voices.
- Wired `SoundRuntime::dispatchCallBox(pp::hud::CallBoxState&)`, `SoundRuntime::dispatchCallBoxEvents()`, `SoundRuntime::stopCallBoxLoop()`, `SoundRuntime::activeCallBoxLoop()`, and `SoundRuntimeStats::dispatchedCallBoxEvents` (`cb_ev` in `formatSoundStatus()`), applying `AreaLimitations::soundPct` scaling and stopping any active loop voice on `SoundRuntime::reset()`.
- Keeps `Native/hud/` free of `Native/audio/` header dependencies.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testCallBoxAudioBridge()` verifying `callbox-changecall-switch` playback with `AreaLimitations` scaling (`soundPct = 50`), `LoopStart` + `as-trex-roar` playback, active loop voice tracking, `LoopStop` termination, repeated `LoopStart` replacement without leaking voices, `cb_ev=` reporting in `formatSoundStatus()`, and `SoundRuntime::reset()` cleanup.

## Verification (Turn 17)
- Build `2153` (`Run-AudioHud.ps1 -Action build -Num 2153`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.5s` with 0 errors and 0 warnings (after fixing `testCallBoxAudioBridge()` expectations in `2151`/`2152` for non-positional gain and lowercased `AudioBank` stem normalization).
- Filtered CTest `2154` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.05s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.13s).
- Full CTest `2155` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.95 sec`). The 8 failures are unrelated Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`).

## Implemented (Turn 18)

### 1. Audio Bus Volume Controller & Ducking (`Native/audio/audio_bus.hpp`, `Native/audio/audio_bus.cpp`)
- Added `pp::audio::AudioBus` (`Master`, `Sfx`, `Ambient`, `Music`, `Ui`) and `pp::audio::AudioBusController` grounded in `PrimalPrey.exe` `strings_gameplay.txt`:
  - `"interfacemusic"` (`0x005F0508`), `"set interfacemusic 0"` (`0x005F5FB0`), `"set interfacemusic 1"` (`0x005F60F8`, `0x005F6140`, `0x005F9FA0`)
  - `"Set music on."` (`0x005F9654`), `"Set music off."` (`0x005F96B4`)
  - `"snd_music"` (`0x00602470`)
- Supports clamped per-bus gain separation, `interfacemusic`/`snd_music` gating, console command execution (`set interfacemusic 0|1`, `snd_music`, `bus <name> <val>`, `duck 0|1`), and deterministic linear ducking ramps attenuating `Ambient` and `Music` while keeping `Sfx` and `Ui` at full level (default duck floor `0.35f` and attack/release `0.08s`/`0.25s` marked `// PLACEHOLDER: pending PrimalPrey.exe parity`).
- Registered `audio/audio_bus.cpp` in `PreyAudioHudTests` in `Native/CMakeLists.txt`.

### 2. `SoundRuntime` Bus Integration (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `SoundRuntime::buses()` and routed `update()` ducking tick, HUD events (`Ui`/`Sfx`), ambient emitters (`Ambient`), weather thunder (`Ambient`), dino/projectile cues (`Sfx`), and callbox events (`Sfx`) through `buses_.applyBusGain(...)` composed with `AreaLimitations`.
- Added `imus=` and `duck=` fields to `formatSoundStatus()` and reset `buses_` in `SoundRuntime::reset()`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testAudioBusController()` covering default unity gains, clamping, `interfacemusic`/`snd_music`/`bus`/`duck` console commands and engine messages, invalid command rejection, ducking attack/release ramps sparing SFX/UI, `SoundRuntime` ambient emitter scaling under bus gain + ducking, `formatSoundStatus()` fields, and `SoundRuntime::reset()`.

## Verification (Turn 18)
- Build `2160` (`Run-AudioHud.ps1 -Action build -Num 2160`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.16s` with 0 errors and 0 warnings.
- Filtered CTest `2161` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.15s).
- Full CTest `2162` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `19.83 sec`). The 8 failures are unrelated Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`).

## Implemented (Turn 19)

### 1. `SoundRuntime` Engine Toggles & Console Dispatcher (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants:
  - `kCmdStopSound = "stopsound"` (`0x005F3C1C`), `kCmdAmbiSounds = "ambisounds"` (`0x005F36BC`)
  - `kMsgSound3DOn = "Set 3D sound buffers on."` (`0x005F94BC`), `kMsgSound3DOff = "Set 3D sound buffers off."` (`0x005F9528`)
  - `kMsgSoundOn = "Set sound on."` (`0x005F9594`), `kMsgSoundOff = "Set sound off."` (`0x005F95F4`)
  - `kMsgStopDisabled = "[SSound::Stop] : Sound is disabled."` (`0x005FBE28`), `kMsgStopNoSounds = "[SSound::Stop] : No sounds playing."` (`0x005FBE50`)
  - `kMsgPlayDisabled = "[SSound::Play] : Sound is disabled."` (`0x005FBF18`), `kMsgListener3DDisabled = "[SSound::_Create3DListener] : 3D Sound is disabled."` (`0x005FBF54`)
- Added runtime toggles (`setSoundEnabled` / `soundEnabled`, `setSound3DEnabled` / `sound3DEnabled`, `setAmbientSoundsEnabled` / `ambientSoundsEnabled`) and `stopAllSounds(std::string*)`.
  - Disabling sound stops active voices/loops/emitters, clears scheduled one-shots, and suppresses new playback across `update()`, `setWeather()`, `triggerThunder()`, `playDinoCueAt()`, `playProjectileImpactAt()`, `scheduleDinoDeathDrop()`, and `dispatchCallBoxEvents()`.
  - Disabling 3D sound forces `params.positional = false` in `scaleParams()`.
  - Disabling ambient sounds stops and suppresses `AmbientEmitter` playback while leaving SFX/UI active.
- Added unified `executeConsoleCommand()` handling `SHOW` / `SOUND SHOW`, `SHOWEMITTER` / `SOUND SHOWEMITTER`, `stopsound` / `SOUND STOP`, `[set] sound`, `[set] sound3d` / `[set] 3dsound`, `[set] ambisounds`, and delegating music/bus/duck commands to `AudioBusController`.
- Added `snd=`, `3d=`, and `ambi=` fields to `formatSoundStatus()` and restored all three flags to `true` in `SoundRuntime::reset()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testSoundRuntimeConsoleAndToggles()` covering idle/disabled/active `stopsound`, `set sound3d 0|1` centered stereo fallback, `ambisounds 0|1` keeping SFX playable, `sound 0|1` playback suppression, `SOUND SHOW` / `SHOWEMITTER`, delegated `set interfacemusic 0`, and `SoundRuntime::reset()`.

## Verification (Turn 19)
- Build `2171` (`Run-AudioHud.ps1 -Action build -Num 2171`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.55s` with 0 errors and 0 warnings (after adding `using namespace pp::audio; using namespace pp::hud;` to `testSoundRuntimeConsoleAndToggles()` following `2170`).
- Filtered CTest `2172` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.17 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.15s).
- Full CTest `2173` (no filter, 82 tests): `74/74` C++ tests passed (`90%` overall, `20.32 sec`). The 8 failures are unrelated Python oracle scripts (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_compare`, `start_height_compare`, `motion_compare`, `tick_compare`, `world_batch_compare`) failing due to missing `capstone`/`pefile` in Python 3.12 (`ModuleNotFoundError`).

## Implemented (Turn 20)

### 1. Unified HUD Runtime Coordinator (`Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Composes `HudConfig`, `HudSpriteCatalog`, `BitmapFontAtlas` (`f_16` large and `f_11` small), `HudScreenState`, `OpticsState`, and `CallBoxState` into a single headless frame coordinator matching `SoundRuntime` on the audio side.
- Grounded `PrimalPrey.exe` `strings_gameplay.txt` HUD cvar constants:
  - `kCvarClHud = "cl_hud"` (`0x005EECFC`)
  - `kCvarClAmmoString = "cl_ammostring"` (`0x005EED28`)
  - `kCvarClHudDepth = "cl_huddepth"` (`0x005EED4C`)
  - `kCvarClShowWind = "cl_showwind"` (`0x005EEE04`)
- `update(snapshot, dtSec, inputs)` advances `CallBoxState`, drains `CallBoxAudioEvent`s, syncs `OpticsState`/`CallBoxState`/`HudTime` into `HudScreenState`, builds base HUD + optics overlay + callbox widget + optional `TsuKeyLegendLayout` + optional `HudPanelLayout` gameinfo dialog, and stably sorts `mergedSprites` back-to-front by layer.
- `executeConsoleCommand()` routes `layout s|h|sm`, `callbox`, optics commands (`setbinoc`, `setscope`, `setscopefov`, `usebinoculars`, `usescope`, `cl_scopeindex`), and `[set] cl_hud|cl_ammostring|cl_showwind|cl_huddepth|tsu_key`.
- Registered `hud/hud_runtime.cpp` in `Native/CMakeLists.txt` under `PreyAudioHudTests`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testHudRuntime()` covering cvar/console routing (including `cl_huddepth`), `setbinoc` hi-res screen sync, `callbox on`/`use`, modal gameinfo panel construction, non-decreasing layer sort order on `mergedSprites`, end-to-end `HudRuntime` -> `SoundRuntime::dispatchCallBoxEvents` handoff, `formatStatus()`, `layout h gameinfo`, and `HudRuntime::reset()`.

## Verification (Turn 20)
- Build `2177` (`Run-AudioHud.ps1 -Action build -Num 2177`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.62s` with 0 errors and 0 warnings (after fixing `HudWeaponState` field names, `deriveDigitFontMetrics` signature, and `makeConstClip` + `populateDefaultCues()` in the new test following `2174`/`2175`/`2176`).
- Filtered CTest `2178` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.18 sec`: `audio_hud_synthetic` 0.01s, `audio_hud_wasapi_smoke` 0.01s, `audio_hud_corpus` 0.17s).
- Full CTest `2179` (no filter, 82 tests): `82/82` passed (`100%`, `20.37 sec`, `Exit=0`).

## Implemented (Turn 21)

### 1. Unified Audio + HUD Session Coordinator (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `pp::audio::AudioHudSession` tying together `pp::audio::SoundRuntime` and `pp::hud::HudRuntime` into a single deterministic headless coordinator:
  - `loadCorpus(audioDir, scriptsDir, stxDir, errors)`: loads WAV corpus + scripts into `SoundRuntime` and STX metadata into `HudRuntime`, collecting diagnostics from both.
  - `step(snapshot, dtSec, hudInputs, audioTriggers, eyeHeight, mixer)`: advances `HudRuntime::update()`, runs `SoundRuntime::update()` (syncing listener + `AreaLimitations`, edge triggers, scheduler, emitters), and forwards drained `CallBoxAudioEvent`s straight into `SoundRuntime::dispatchCallBoxEvents()`.
  - `executeConsoleCommand()`: unified routing across `SoundRuntime` and `HudRuntime`.
  - `formatStatus()`: combined multi-line status report (`AudioHudSession:`, `HudRuntime`, and `SoundRuntime`).
  - `reset()`: resets HUD state, sound runtime state, and session counters.
- Registered `audio/audio_hud_session.cpp` in `Native/CMakeLists.txt` under `PreyAudioHudTests`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testAudioHudSession()` covering console command routing (`sound off/on`, `cl_huddepth`, `setbinoc 1`, `callbox on/use`, unknown command), listener sync with eye height, footstep trigger dispatch, automatic CallBox audio event forwarding, `formatStatus()`, and `reset()`.
- Added corpus-level `AudioHudSession::loadCorpus()` + `step()` verification in `runCorpusTests()`.

## Verification (Turn 21)
- Build `2183` (`Run-AudioHud.ps1 -Action build -Num 2183`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.71s` with 0 errors and 0 warnings (after fixing `HudSnapshot`/`HudWeaponState` field names from `2180` and `setbinoc 1` syntax from `2182`).
- Filtered CTest `2184` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.24 sec`: `audio_hud_synthetic` 0.04s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2185` (no filter, 82 tests): `82/82` passed (`100%`, `20.02 sec`, `Exit=0`).

## Implemented (Turn 22)

### 1. Authentic `PlayerSounds` Table & Surface Footsteps (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `pp::audio::FootstepSurface` (`Dirt`, `Water`, `Mud`, `Stone`), `footstepSurfaceCueId()`, and `bindPlayerSoundCues(cues, bank)` grounded in `PrimalPrey.exe` `_local_disasm/strings_gameplay.txt`:
  - `footstep01` (`0x005FAC64`), `footstep02` (`0x005FAC80`) -> `player:foot:dirt`
  - `footstep-water01` (`0x005FAC9C`), `footstep-water02` (`0x005FACC0`) -> `player:foot:water`
  - `footstep-mud01` (`0x005FACE4`), `footstep-mud02` (`0x005FAD04`) -> `player:foot:mud`
  - `footstep-stone01` (`0x005FAD24`), `footstep-stone02` (`0x005FAD48`) -> `player:foot:stone`
  - `player-pain01` (`0x005FAD90`), `player-pain02` (`0x005FADB0`), `player-pain03` (`0x005FADD0`) -> `player:pain`
  - `bone crunch` (`0x005FAE10`) -> `player:bone_crunch`
- Extended `HudAudioTriggers` with `footstepSurface` (preserving legacy `footstepInWater` override) and `boneCrunch`.
- Updated `HudAudioDispatcher::diff()` to emit `player:foot:*`, `player:pain` on `vitals.health` decrease, and `player:bone_crunch` on `boneCrunch` trigger, keeping category fallback intact for minimal synthetic banks.
- Wired `bindPlayerSoundCues(cues_, bank_)` into `SoundRuntime::loadCorpus()` and `SoundRuntime::populateDefaultCues()`, exposing `SoundRuntime::boundPlayerCues()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic test coverage in `testHudAudioBridge()` for all 12 `PlayerSounds` bindings, `FootstepSurface::Mud`/`Stone`, `vitals.health` pain edge, and `boneCrunch`.
- Added corpus assertions in `runCorpusTests()` verifying all 12 authentic `PlayerSounds` WAVs bind and resolve (`footstep-mud01`, `footstep-stone01`, `player-pain01`, `bone crunch`).

## Verification (Turn 22)
- Build `2190` (`Run-AudioHud.ps1 -Action build -Num 2190`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.73s` with 0 errors and 0 warnings.
- Filtered CTest `2191` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.24 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2192` (no filter, 82 tests): `82/82` passed (`100%`, `19.85 sec`, `Exit=0`).

## Implemented (Turn 23)

### 1. Authentic `WeaponSounds` Table & `snd_3d*` Cvars (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `kWeaponCue*` constants and `bindWeaponSoundCues(cues, bank)` grounded in `PrimalPrey.exe` `_local_disasm/strings_gameplay.txt` and companion `ws-*.wav` corpus stems:
  - `ws-electron-rod` (`0x005F3B8C`), `ws-electron-rod-humloop`
  - `ws-mine-beep` (`0x005F21A8`), `ws-mine-explosion`
  - `ws-railgun-fire`, `ws-railgun-loop` (`0x005F3E08`), `ws-railgun-powerup` (`0x005F3DEC`)
  - `ws-rifle-fire01`, `ws-rifle-load` (`0x005F40D4`), `ws-rifle-cock`
  - `ws-shotgun-fire`, `ws-shotgun-load` (`0x005F41E4`), `ws-shotgun-cock`
  - `ws-shrinkray-fire`, `ws-shrinkray-hum-loop` (`0x005F4354`)
  - `ws-sonic-fire` (`0x005F4408`)
  - `ws-stasis-mine`, `ws-stasis-powerup` (`0x005F44D0`)
  - `ws-trank-fire`, `ws-trank_rifle-fire`, `ws-trank-load` (`0x005F4590`, `0x005F464C`)
  - `ws-foamgun-load` (`0x005F3CCC`; absent from the 118-file corpus, skipped cleanly when not in `bank`).
- Wired `bindWeaponSoundCues(cues_, bank_)` into `SoundRuntime::loadCorpus()` and `SoundRuntime::populateDefaultCues()`, exposing `SoundRuntime::boundWeaponCues()`.
- Added `PrimalPrey.exe` 3D audio cvars in `SoundRuntime`:
  - `kCvarSnd3DEnabled = "snd_3denabled"` (`0x006023F8`)
  - `kCvarSnd3DResolution = "snd_3dresolution"` (`0x00602408`; clamped `[0, 3]`, marked `// PLACEHOLDER: pending PrimalPrey.exe parity` for exact DirectSound mode table)
  - `kCvarSnd3DSoftware = "snd_3dsoftware"` (`0x0060241C`)
- Routed all three cvars in `SoundRuntime::executeConsoleCommand()`, reported `3dres=` and `3dsw=` in `formatSoundStatus()`, and restored defaults in `reset()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic test coverage in `testHudAudioBridge()` for all 21 corpus weapon stems and `weapon:trank:fire` round-robin cycling (`ws-trank-fire` / `ws-trank_rifle-fire`).
- Added `snd_3denabled`, `snd_3dresolution` clamping, `snd_3dsoftware`, `SOUND SHOW` formatting, and `reset()` checks in `testSoundRuntimeConsoleAndToggles()`.
- Added corpus assertions in `runCorpusTests()` verifying `boundWeaponCues() == 21` and playback resolution of `ws-railgun-loop`, `ws-shrinkray-hum-loop`, `ws-mine-beep`, `ws-sonic-fire`, and `ws-electron-rod`.

## Verification (Turn 23)
- Build `2200` / `2202` (`Run-AudioHud.ps1 -Action build -Num 2202`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.35s` with 0 errors and 0 warnings.
- Filtered CTest `2203` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.24 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2204` (no filter, 82 tests): `82/82` passed (`100%`, `20.42 sec`, `Exit=0`).

## Implemented (Turn 24)

### 1. Audio (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added explicit `kPlayerCueDeath`, `kPlayerCueQuicksand`, `kAmbientCue*`, `kWorldCueVortex*`, and `kUiCue*` constants and `bindWorldAndUiSoundCues(cues, bank)` covering all 34 remaining non-dinosaur corpus stems in `H:\PP-scratch\native\verify-1215\corpus\audio`:
  - Player hazard: `player-death`, `player-in-quicksand`
  - Ambient: `as-water-loop`, `swamp`, `lava`, `wildlifeloop`, `an-dragonfly`, `anphibian`/`anphibian02`/`anphibian03`, `as-insect-01`/`as-insect-02`, `as-smalldino01`/`as-smalldino02`/`as-smalldino03`, `bird-call01`/`bird-call02`/`bird-call03`, `frogs01`/`frogs02`/`frogs03`, `jungle-animal01`/`jungle-animal02`
  - World / Vortex: `vortex1`, `vortex2`, `claimvortex`
  - UI / Transition: `ms-mouseclick`, `ms-mouseover`, `tsu-on`, `tsu-off`, `transition-in`, `transition-out`, `dynointro`, `dyno`
- Wired `bindWorldAndUiSoundCues(cues_, bank_)` into `SoundRuntime::loadCorpus()` and `SoundRuntime::populateDefaultCues()`, exposing `SoundRuntime::boundWorldUiCues()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic test coverage in `testHudAudioBridge()` for all 34 world/ambient/UI/hazard stems and `ambient:amphibian` round-robin cycling (`anphibian` / `anphibian02` / `anphibian03`).
- Added corpus assertions in `runCorpusTests()` verifying `boundWorldUiCues() == 34` and playback resolution of `vortex1`, `vortex2`, `swamp`, `lava`, `tsu-on`, and `player-in-quicksand`.

## Verification (Turn 24)
- Build `2210` (`Run-AudioHud.ps1 -Action build -Num 2210`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.95s` with 0 errors and 0 warnings.
- Filtered CTest `2211` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.26 sec`: `audio_hud_synthetic` 0.04s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.23s).
- Full CTest `2212` (no filter, 82 tests): `82/82` passed (`100%`, `20.47 sec`, `Exit=0`).

## Implemented (Turn 25)

### 1. Audio Cue Coverage Auditing & 118/118 Corpus Binding (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `AudioCueTable::containsStem()`, `AudioCueTable::entries()`, `CueCoverageReport`, and `auditBankCueCoverage(bank, cues)` reporting `totalClips`, `boundClips`, `unboundStems`, and `missingCueStems`.
- Added explicit `kCallBoxCueSwitch`, `kCallBoxCueLoop`, `kWeatherCueRain`, `kWeatherCueThunder`, `kDinoCueDeathDrop`, `kDinoCueQuetzalLegacy` constants and `bindCorpusResidualSoundCues(cues, bank)` binding the 7 remaining corpus stems (`callbox-changecall-switch`, `callbox-loop`, `rain`, `thunder01`, `thunder02`, `dyno-death-drop`, `as-quetzalcoatlus-roar3old`).
- Wired `bindCorpusResidualSoundCues(cues_, bank_)` into `SoundRuntime::loadCorpus()` and `SoundRuntime::populateDefaultCues()`, exposed `SoundRuntime::boundResidualCues()` and `SoundRuntime::auditCueCoverage()`, and added `cov=<bound>/<total>` to `formatSoundStatus()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic coverage for `bindCorpusResidualSoundCues` (7 stems) and `auditBankCueCoverage` (unbound detection, complete coverage, and missing cue stem detection).
- Added corpus assertions proving `SoundRuntime` binds **118/118** corpus `.wav` stems and resolving `callbox:switch`, `callbox:loop`, `weather:rain`, `weather:thunder` (`thunder01` / `thunder02`), `dino:death_drop`, and `dino:quetzalcoatlus:legacy`.

## Verification (Turn 25)
- Build `2220` (`Run-AudioHud.ps1 -Action build -Num 2220`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `9.53s` with 0 errors and 0 warnings.
- Filtered CTest `2221` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.25 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 0.22s).
- Full CTest `2222` (no filter, 82 tests): `82/82` passed (`100%`, `20.46 sec`, `Exit=0`).

## Implemented (Turn 26)

### 1. Weather Ambient Bus/Duck/AreaLimitations Scaling & `ambisounds` Gating (`Native/audio/weather_audio.hpp`, `Native/audio/weather_audio.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added external `gainScale` support to `WeatherAudioController::setActiveElement()`, `updateElementCount()`, and new `applyLoopGainScale()`, exposing `currentGainScale()` and `effectiveLoopGain()` while keeping raw weather-intensity `currentLoopGain()` / `currentLoopMillibels()` unchanged.
- Added `SoundRuntime::ambientGainScale()` combining `AreaLimitations::soundPct` (VA `0x005F331C`) with `AudioBusController::effectiveGain(AudioBus::Ambient)` (including ducking).
- Wired live weather loop scaling into `SoundRuntime::setWeather()`, `updateWeatherIntensity()`, and `SoundRuntime::update(..., mixer)`.
- Tightened `ambisounds` (VA `0x005F36BC`) gating: `setAmbientSoundsEnabled(false)` now stops the active weather bed loop in addition to map emitters, and `setWeather()` / `triggerThunder()` return early when `ambientSoundsEnabled_` is false.
- Extended `SoundRuntime::formatSoundStatus()` (`SOUND SHOW`, VA `0x005F07AC`) with `wx=<element|none>`, `wx_gain=<effectiveLoopGain>`, and `cb_loop=<0|1>`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic verification of `WeatherAudioController::applyLoopGainScale()` preserving raw gain while attenuating `effectiveLoopGain()` and mixed amplitude.
- Extended `SOUND SHOW` synthetic assertion to verify `wx=none` and `cb_loop=0`.
- Extended corpus `SoundRuntime` tests to verify `wx=WeatherElementRain`, `wx_gain=`, `cb_loop=0`, live `Ambient` bus × `AreaLimitations::soundPct` weather scaling (`0.5 * 0.5 = 0.25`), and `ambisounds 0` stopping the rain loop and suppressing `setWeather()` / `triggerThunder()`.

## Verification (Turn 26)
- Build `2230` (`Run-AudioHud.ps1 -Action build -Num 2230`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `6.37s` with 0 errors and 0 warnings (`Exit=0`).
- Filtered CTest `2231` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.27 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.25s).
- Full CTest `2232` (no filter, 82 tests): `82/82` passed (`100%`, `20.37 sec`, `Exit=0`).

## Implemented (Turn 27)

### 1. Live CallBox Loop Scaling & Stale Handle Pruning (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Shared `kCallBoxLoopBaseGain = 0.6f` between `dispatchCallBoxEvents()` and `SoundRuntime`.
- Added `SoundRuntime::sfxGainScale()` combining `AreaLimitations::soundPct` (VA `0x005F331C`) with `AudioBusController::effectiveGain(AudioBus::Sfx)` (including ducking), plus `SoundRuntime::callBoxLoopGain()` and `callBoxLoopEffectiveGain_` tracking.
- In `SoundRuntime::update(..., mixer)`: prunes stale `callBoxLoopVoice_` handles when `!backend_.isPlaying(callBoxLoopVoice_)` and live-updates active callbox loop gain/params on `mixer` with `loop = true`.
- Reset `callBoxLoopEffectiveGain_` in `SoundRuntime::stopCallBoxLoop()` (and `reset()`).
- Extended `SoundRuntime::formatSoundStatus()` (`SOUND SHOW`, VA `0x005F07AC`) with `cb_gain=<callBoxLoopGain>` alongside `cb_loop=<0|1>`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Verified `callBoxLoopGain()` at start under `AreaLimitations::soundPct = 50%`, live scaling under `AudioBus::Sfx = 0.5` × `soundPct = 25%` (`0.6 * 0.125 = 0.075`), `SOUND SHOW` reporting `cb_loop=1` / `cb_gain=0.1` (and `cb_gain=0.0` when inactive in both synthetic and corpus tests), and stale handle pruning after an external `mixer.stop(firstLoop)`.
- Updated `cb_ev=5` assertion to account for the restarted callbox loop test.

## Verification (Turn 27)
- Build `2236` (`Run-AudioHud.ps1 -Action build -Num 2236`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.81s` with 0 errors and 0 warnings (`Exit=0`). (Earlier build `2234` also succeeded before updating `cb_ev=5`.)
- Filtered CTest `2237` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.26 sec`: `audio_hud_synthetic` 0.05s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.22s).
- Full CTest `2238` (no filter, 82 tests): `82/82` passed (`100%`, `20.07 sec`, `Exit=0`).

## Implemented (Turn 28)

### 1. Fire-Time Scaling for Scheduled Sounds & Stale Weather Loop Pruning (`Native/audio/sound_scene.hpp`, `Native/audio/sound_scene.cpp`, `Native/audio/sound_runtime.cpp`)
- Added optional `paramsTransform` callback (`std::function<SpatialSoundParams(SpatialSoundParams)>`) to `ScheduledSoundQueue::tick()` so scheduled one-shots can evaluate live audio state when they actually fire rather than relying on stale schedule-time snapshots.
- Updated `SoundRuntime::scheduleDinoDeathDrop()` to store unscaled `params` and updated `SoundRuntime::update()` to pass `[this](SpatialSoundParams p) { return scaleParams(p, AudioBus::Sfx); }` into `scheduler_.tick(...)`, ensuring live `AreaLimitations::soundPct`, `AudioBus::Sfx`, ducking, and `sound3DEnabled` changes apply when delayed death-drop cues fire.
- Added stale weather loop handle pruning in `SoundRuntime::update()`: when `weather_.loopVoice() != kInvalidVoice && !backend_.isPlaying(weather_.loopVoice())`, `weather_.stopLoop(backend_)` clears the dead handle, `activeElementName_`, and gain state cleanly (matching Turn 27's callbox loop pruning).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic test proving `SoundRuntime::update()` prunes a stale weather loop handle after an external `mixer.stop()`.
- Added synthetic test proving a scheduled death-drop scales at fire time under changed `AreaLimitations::soundPct` (50%), `AudioBus::Sfx` (0.5), and `sound3DEnabled = false` (`0.25` L/R non-positional gain).
- Updated `SoundRuntimeStats` counter expectation (`updateCalls == 6`, `firedScheduledEvents == 2`).
- Added corpus test proving external `rtMixer.stop(wxLoop)` prunes `weather().loopVoice()` and clears `activeElementName()` and `effectiveLoopGain()` before restarting for the `ambisounds 0` check.

## Verification (Turn 28)
- Build `2241` (`Run-AudioHud.ps1 -Action build -Num 2241`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.81s` with 0 errors and 0 warnings (`Exit=0`). (Earlier build `2240` caught 3 test field names on `WeatherElementAudio`.)
- Filtered CTest `2242` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.27 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 0.25s).
- Full CTest `2243` (no filter, 82 tests): `82/82` passed (`100%`, `20.80 sec`, `Exit=0`).

## Implemented (Turn 29)

### 1. Backend-Agnostic Live Voice Updates (`Native/audio/audio_mixer.hpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`, `Native/audio/weather_audio.hpp`, `Native/audio/weather_audio.cpp`, `Native/audio/sound_runtime.cpp`)
- Added `virtual bool updateVoiceParams(VoiceHandle, const SpatialSoundParams&) noexcept { return false; }` to `IAudioBackend` so live parameter/gain updates work across any backend without requiring callers to pass a raw `SoftwareAudioMixer*`.
- Marked `SoftwareAudioMixer::updateVoiceParams(...)` as `override` and implemented thread-safe `WasapiAudioBackend::updateVoiceParams(...)` (guarded by `mixerMutex_`, forwarding to `mixer_.updateVoiceParams(...)`).
- Generalized `WeatherAudioController::updateElementCount(...)` and `WeatherAudioController::applyLoopGainScale(...)` from `SoftwareAudioMixer*` to `IAudioBackend*` (100% source-compatible with `&mixer`).
- Updated `SoundRuntime::update(...)`, `SoundRuntime::updateEmitters(...)`, and `SoundRuntime::updateWeatherIntensity(...)` to fall back to `backend_` when `mixer == nullptr`, ensuring weather loops, `SDECallBox` standby loops, and positioned ambient emitters remain live-scaled on `WasapiAudioBackend` and headless `SoundRuntime::update(snap, dt)` calls.
- Fixed `SoundRuntime::stopAllSounds()` early-return guard to also check `weather_.loopVoice()` and emitter `activeVoice` handles so stale handles are cleaned even when `backend_.activeVoiceCount() == 0`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added synthetic test verifying `NullAudioBackend::updateVoiceParams` and `WasapiAudioBackend` stub return `false`, and `SoftwareAudioMixer::updateVoiceParams` rejects `kInvalidVoice`.
- Added synthetic test verifying `SoundRuntime::update(snap, 0.016)` with `mixer == nullptr` live-scales the weather loop amplitude in the underlying `SoftwareAudioMixer` via `IAudioBackend::updateVoiceParams` (`AreaLimitations::soundPct = 25%`).
- Added synthetic test verifying `SoundRuntime::stopAllSounds()` clears a stale `weather_.loopVoice()` handle and `activeElementName()` even when `activeVoiceCount() == 0`.

## Verification (Turn 29)
- Build `2244` (`Run-AudioHud.ps1 -Action build -Num 2244`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `9.68s` with 0 errors and 0 warnings (`Exit=0`).
- Filtered CTest `2245` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.24 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.22s).
- Full CTest `2246` (no filter, 82 tests): `82/82` passed (`100%`, `20.52 sec`, `Exit=0`).

## Implemented (Turn 30)

### 1. Backend-Agnostic `IAudioBackend*` Live Targets & Emitter Lifecycle (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`, `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Generalized the optional live-update override parameter on `SoundRuntime::update(...)`, `SoundRuntime::updateEmitters(...)`, `SoundRuntime::updateWeatherIntensity(...)`, and `AudioHudSession::step(...)` from `SoftwareAudioMixer*` to `IAudioBackend*` (100% source-compatible with existing `&mixer` callers).
- Updated `SoundRuntime::updateWeatherIntensity(...)` to prune a stale `weather_.loopVoice()` handle if the backend stopped it externally.
- Cleared `stats_.activeEmitters = 0` immediately in `SoundRuntime::setSoundEnabled(false)`, `SoundRuntime::setAmbientSoundsEnabled(false)`, and `SoundRuntime::stopAllSounds()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `WasapiAudioBackend::updateVoiceParams(kInvalidVoice, ...)` check in `testWasapiSmoke`.
- Added `testLiveTargetAndEmitterLifecycle()` verifying:
  - `AudioHudSession::step(...)` and `SoundRuntime::updateWeatherIntensity(...)` route live `updateVoiceParams` calls to a custom `IAudioBackend*` override.
  - `SoundRuntime::updateWeatherIntensity(...)` prunes a stale weather loop handle stopped externally on the backend.
  - `stats_.activeEmitters` drops to `0` immediately on `setAmbientSoundsEnabled(false)`, `stopAllSounds()`, and `setSoundEnabled(false)`.

## Verification (Turn 30)
- Build `2252` (`Run-AudioHud.ps1 -Action build -Num 2252`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `1.94s` with 0 errors and 0 warnings (`Exit=0`). (Earlier build `2250` + test `2251` caught an unintended duplicate `activeEmitters = 0` replacement at the end of `SoundRuntime::update()`.)
- Filtered CTest `2253` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.01s, `audio_hud_corpus` 0.20s).
- Full CTest `2254` (no filter, 82 tests): `82/82` passed (`100%`, `20.16 sec`, `Exit=0`).

## Implemented (Turn 31)

### 1. Immediate Emitter Counter Sync & Diagnostics (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `SoundRuntime::syncActiveEmitterCount()` and called it when stopping a live emitter voice inside `addEmitter()` (replacement), `removeEmitter()`, and `setEmitterActive(id, false)`, keeping `stats_.activeEmitters` and `stats_.activeVoices` immediately accurate without waiting for the next `update()`.
- Updated `SoundRuntime::stopAllEmitters()` to also refresh `stats_.activeVoices`.
- Added `dino_ev=` and `proj_ev=` counters to `SoundRuntime::formatSoundStatus()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testLiveTargetAndEmitterLifecycle()` to verify immediate `activeEmitters`/`activeVoices` synchronization on `setEmitterActive(false)`, `addEmitter()` replacement, and `removeEmitter()`, plus `dino_ev=` and `proj_ev=` presence in `formatSoundStatus()`.

## Verification (Turn 31)
- Build `2255` (`Run-AudioHud.ps1 -Action build -Num 2255`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.7s` with 0 errors and 0 warnings (`Exit=0`).
- Filtered CTest `2256` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2257` (no filter, 82 tests): `82/82` passed (`100%`, `20.29 sec`, `Exit=0`).

## Implemented (Turn 32)

### 1. `SDECrosshair` Bar Frame Indices & Target Raycast Throttle Parity (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`)
- Added exact `SDECrosshair::vtable[4]` (`0x0044010A`, `vt=0x005C1B30`) material/frame index constants and write order:
  - `kCrosshairBarFrameOff = 0` (`[ebp-0x20]`, when `[this+0xa4] > 0`)
  - `kCrosshairBarFrameDim = 1` (`[ebp-0x1c]`, base/unlit frame)
  - `kCrosshairBarFrameActive = 2` (`[ebp-0x28]`, when `[this+0xbc] <= idx`)
  - `kCrosshairBarPaletteStride = 3` (`+3` shift at `0x0044016B..0x0044017D` when `[this+0xb8] == 1`)
  - Added `CrosshairBarSegment::frameIndex` and optional `barHidden` parameter on `computeCrosshairBarSegments()`.
- Added exact `SDECrosshair::vtable[14]` (`0x004413AD`, `vt=0x005C1B30`) target raycast constants and deterministic throttle helper `CrosshairTargetProbe`:
  - `kCrosshairTargetRaycastIntervalMs = 250` (`add ecx, 0xfa` at `0x00441449` vs tick `[0x70ecc0]`)
  - `kCrosshairTargetRaycastRange = 1024.0f` (`push 0x44800000` at `0x004414EB`)
  - `kCrosshairTargetNoHitDistance = -1.0f` (`mov [eax], 0xbf800000` at `0x0044143D`)
  - Unsigned tick subtraction handles 32-bit `GetTickCount()` wraparound.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying default bar frame indices (`dim=1`, `active=2`), alternate palette `+3` shift (`dim=4`, `active=5`), and `barHidden` override (`off=0`/`3`).
- Added `CrosshairTargetProbe` synthetic tests covering immediate first raycast, valid distance recording, `250 ms` inclusive throttle, `1024.0f` max range rejection, negative miss sentinel, 32-bit tick wraparound, and `reset()`.

## Verification (Turn 32)
- Build `2260` (`Run-AudioHud.ps1 -Action build -Num 2260`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `9.96s` with 0 errors and 0 warnings (`Exit=0`).
- Filtered CTest `2261` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.26 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.24s).
- Full CTest `2262` (no filter, 82 tests): `82/82` passed (`100%`, `21.31 sec`, `Exit=0`).

## Implemented (Turn 33)

### 1. Scoped-Weapon State Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded in `PrimalPrey.exe` (SHA-256 `4FE6AEB8...B6278`) `disasm_gameplay.txt`:
  - `SDWRail::vtable[2]` (`0x00463E2B`, `vt=0x005C2254`)
  - `SDWRifle::vtable[2]` (`0x00465025`, `vt=0x005C22A8`)
  - `SDWTranqR::vtable[2]` (`0x00466C68`, `vt=0x005C24A0`)
- Added `kWeaponScopeCancelStateA = 3` and `kWeaponScopeCancelStateB = 4` matching the `int16 [this + 0x80]` checks that forcibly clear `[this + 0x1a0]` (`zoomed = 0`).
- Added `WeaponScopeState` (`hasScope` `[this + 0x198]` defaulting to `false`, `zoomFov` `[this + 0x19c]`, `zoomed` `[this + 0x1a0]`, `weaponState` `[this + 0x80]`) with `loadScope()`, `useScope()`, `setWeaponState()`, `queryZoomFov()`, and `queryZoomed()`.
- Extended `OpticsState` with `loadScope()`, `unloadScope()`, `hasScopeLoaded()`, `setWeaponState()`, `weaponState()`, scope-loaded gating in `setScope()` / `usescope`, weapon-state `3`/`4` cancellation, and `"loadscope"` console command support (keeping `hasScopeLoaded_ = true` by default for backward compatibility with existing tests/callers).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudOptics()` with `WeaponScopeState` assertions covering default unloaded state, `usescope` refusal before `loadscope`, `loadscope` returning `1`, `zoomfov` query, and forced unzoom on weapon states `3` and `4`.
- Added `OpticsState` assertions verifying `unloadScope()` gating on `setScope(true)` / `usescope 1`, re-enabling via `loadscope`, and clearing active scope on weapon states `3` and `4`.

## Verification (Turn 33)
- Build `2263` (`Run-AudioHud.ps1 -Action build -Num 2263`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.86s` with 0 errors and 0 warnings (`Exit=0`).
- Filtered CTest `2264` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2265` (no filter, 82 tests): `82/82` passed (`100%`, `20.52 sec`, `Exit=0`).

## Implemented (Turn 34)

### 1. Equipped-Weapon Loop Lifecycle Parity (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- Grounded in `PrimalPrey.exe` (SHA-256 `4FE6AEB8...B6278`) `disasm_gameplay.txt` and `strings_gameplay.txt`:
  - `SDWRail::vtable[1]` (`0x00463D3B`, `vt=0x005C2254`): loads `"ws-railgun-loop"` (`0x005F3E08`) from `"Weapon"` into `[this + 0x1a4]`.
  - `SDWRail::vtable[17]` (`0x00464086`): starts `[this + 0x1a4]` looping (`arg = 1`).
  - `SDWRail::vtable[18]` (`0x004640C8`): stops `[this + 0x1a4]`.
  - `SDWShrink::vtable[17]` (`0x00465EE3`, `vt=0x005C2350`): starts `[this + 0x198]` (`"ws-shrinkray-hum-loop"` `0x005F4354`) looping (`arg = 1`).
  - `SDWShrink::vtable[18]` (`0x00465F25`): stops `[this + 0x198]`.
- Added `kWeaponLoopBaseGain = 0.55f` (`// PLACEHOLDER: pending PrimalPrey.exe parity`).
- Added `weaponIdleLoopCueForName()` (case-insensitive substring map for `"rail"` → `kWeaponCueRailgunLoop`, `"shrink"` → `kWeaponCueShrinkrayLoop`, `"electron"` → `kWeaponCueElectronRodLoop` corpus companion, else empty).
- Added `WeaponLoopController` managing a single active weapon loop voice handle:
  - `update()` starts looping voices on equip, stops the previous loop on weapon switch/unequip, keeps the same handle and live-scales gain on redundant same-weapon updates, and prunes stale handles automatically.
  - `updateGain()`, `stop()`, and `reset()` provide live scaling and clean idempotent teardown.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testWeaponLoopController()` covering cue name mapping (`Railgun`, `SDWRail`, `Shrink Ray`, `SDWShrink`, `ElectronRod`, `Rifle`, `""`), equip loop start, same-weapon handle preservation + gain live-scaling, cross-weapon switch stop/start, `updateGain()`, stale handle prune + restart, non-looping weapon stop, and idempotent `stop()`.

## Verification (Turn 34)
- Build `2267` (`Run-AudioHud.ps1 -Action build -Num 2267`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.99s` with 0 errors and 0 warnings (`Exit=0`). (Run `2266` caught a 2-arg `SoftwareAudioMixer` constructor call in the new test, fixed immediately.)
- Filtered CTest `2268` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.26 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.24s).
- Full CTest `2269` (no filter, 82 tests): `82/82` passed (`100%`, `20.85 sec`, `Exit=0`).


## Implemented (Turn 35)

### Audio (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added optional `IAudioBackend* liveTarget = nullptr` parameter to `WeaponLoopController::update()` so live gain updates for an already-playing weapon hum loop route through `liveTarget` (while start/stop always go through `backend`).
- Wired `WeaponLoopController` into `SoundRuntime`:
  - `SoundRuntime::update()` now keeps the equipped-weapon idle loop (`SDWRail` / `SDWShrink` vtable[17]/[18], `ElectronRod` corpus companion) synchronized with `snapshot.weapon.name` and live-scaled by `Sfx` bus gain, ducking, and `AreaLimitations::soundPct` via `resolvedTarget`.
  - Added `stopWeaponLoop()`, `activeWeaponLoop()`, `activeWeaponLoopCue()`, `weaponLoopGain()`, and `weaponLoop()` accessors matching `callBoxLoop*`.
  - `setSoundEnabled(false)`, `stopAllSounds()`, and `reset()` cleanly stop the weapon loop; `stopAllSounds()` also accounts for `weaponLoop_.isActive()` in its idle guard.
  - `formatSoundStatus()` now reports `wp_loop=` and `wp_gain=`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testSoundRuntimeWeaponLoop()` verifying end-to-end `AudioHudSession::step()` / `SoundRuntime::update()` Railgun start, `formatSoundStatus()` `wp_loop=`/`wp_gain=`, `AreaLimitations` + `Sfx` bus live-scaling through a `LiveSpy` `liveTarget`, weapon switch (`SDWShrink`), non-looping weapon stop (`Rifle`), `stopAllSounds()`, `setSoundEnabled(false)`, and `reset()`.

## Verification (Turn 35)
- Build `2271` (`Run-AudioHud.ps1 -Action build -Num 2271`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `2.9s` (`Exit=0`). (Initial build `2270` caught missing `noexcept`/`outputSampleRate` overrides on the new `LiveSpy` test double, fixed immediately.)
- Filtered CTest `2272` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.28 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 0.26s).
- Full CTest `2273` (no filter, 82 tests): `82/82` passed (`100%`, `20.44 sec`, `Exit=0`).

## Implemented (Turn 36)

### Audio (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- Added `weaponFireCueForName()` and `weaponReloadCueForName()` mapping equipped weapon names/classes (e.g. `Railgun`, `SDWRail`, `Shotgun`, `Shrink Ray`, `Sonic Cannon`, `Tranq Rifle`, `SDWTranqR`, `ElectronRod`, `Hunting Rifle`, `Foamgun`) to the already-bound `kWeaponCue*` identifiers grounded in `PrimalPrey.exe` `strings_gameplay.txt` (`VAs 0x005F21A8..0x005F464C`) and corpus `ws-*.wav` stems, checking `tranq`/`trank` before `rifle` so tranquilizer rifles never collide with hunting rifles.
- Moved `containsCaseInsensitive()` into the top anonymous namespace so both `HudAudioDispatcher::diff()` and `weapon*CueForName()` share it without duplication.
- Updated `HudAudioDispatcher::diff()` to:
  - Emit weapon-specific fire/reload cue IDs when mapped (retaining generic `WeaponFire`/`WeaponReload` category fallback when unbound in minimal banks or unmapped weapons).
  - Emit `kPlayerCueDeath` (`"player-death"`, gain `1.0f`) when player health transitions from `> 0.0f` to `<= 0.0f`, while non-lethal damage continues emitting `kPlayerCuePain` (`"player-pain01..03"`, gain `0.9f`).

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests for `weaponFireCueForName()` and `weaponReloadCueForName()` including `Tranq Rifle` / `SDWTranqR` precedence over `rifle`, unmapped/empty strings, and end-to-end `HudAudioDispatcher` dispatch of `ws-shotgun-fire`, `ws-shotgun-load`, `weapon:trank:fire`, and `player-death`.

## Verification (Turn 36)
- Build `2274` (`Run-AudioHud.ps1 -Action build -Num 2274`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.31s` (`Exit=0`).
- Filtered CTest `2275` (`-Filter audio_hud`): `3/3` passed (`100%`, `1.25 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 1.22s).
- Full CTest `2276` (no filter, 82 tests): `82/82` passed (`100%`, `20.99 sec`, `Exit=0`).

## Implemented (Turn 37)

### Audio (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- Extended `weaponFireCueForName()` to map `stasis` -> `kWeaponCueStasisMine` and `mine` -> `kWeaponCueMineBeep` (`"ws-mine-beep"`, VA `0x005F21A8`).
- Added `weaponCockCueForName()` mapping `shot` -> `kWeaponCueShotgunCock` and `rifle` -> `kWeaponCueRifleCock` (returning empty for `tranq`/`trank` so tranquilizer rifles never collide with hunting rifles).
- Added `weaponPowerupCueForName()` mapping `rail` -> `kWeaponCueRailgunPowerup` (`"ws-railgun-powerup"`, VA `0x005F3DEC`) and `stasis` -> `kWeaponCueStasisPowerup` (`"ws-stasis-powerup"`, VA `0x005F44D0`).
- Updated `HudAudioDispatcher::diff()` to:
  - Emit `weaponCockCueForName()` (gain `0.85f`) when reload finishes on the same weapon slot (`sameSlot && previous_.weapon.reloading && !current.weapon.reloading`).
  - Emit `weaponPowerupCueForName()` (gain `0.8f`) when switching onto a weapon slot with a power-up cue (`!sameSlot`).

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `weaponFireCueForName()` checks for `Stasis Mine`, `SDWStasis`, and `Proximity Mine`.
- Added unit tests for `weaponCockCueForName()` (including `Tranq Rifle` / `SDWTranqR` precedence) and `weaponPowerupCueForName()` (`Railgun`, `SDWRail`, `Stasis Mine`, `SDWStasis`).
- Added end-to-end `HudAudioDispatcher` checks verifying emission of `weapon:shotgun:cock` on reload finish, `weapon:railgun:powerup` and `weapon:stasis:powerup` on slot switch, and `weapon:stasis:mine` on stasis deploy.

## Verification (Turn 37)
- Build `2277` (`Run-AudioHud.ps1 -Action build -Num 2277`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.35s` (`Exit=0`).
- Filtered CTest `2278` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.25 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.23s).
- Full CTest `2279` (no filter, 82 tests): `82/82` passed (`100%`, `20.50 sec`, `Exit=0`).

## Implemented (Turn 38)

### Audio (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.cpp`)
- Added `quicksand`, `mineExplosion`, and `vortexClaim` fields to `HudAudioTriggers` and emitted `kPlayerCueQuicksand` (`"player:quicksand"`, gain `0.7f`), `kWeaponCueMineExplosion` (`"weapon:mine:explosion"`, gain `1.0f`), and `kWorldCueVortexClaim` (`"world:vortex_claim"`, gain `0.9f`) in `HudAudioDispatcher::diff()`.
- Updated `SoundRuntime::update()` to pass an empty weapon name to `WeaponLoopController::update()` when `snapshot.vitals.health <= 0.0f` so equipped-weapon idle hum loops (`SDWRail` / `SDWShrink` / `ElectronRod`) stop immediately on player death.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `HudAudioDispatcher` verification for `quicksand`, `mineExplosion`, and `vortexClaim` trigger emission in `testHudAudioBridge()`.
- Added `SoundRuntime` / `AudioHudSession` verification that player death (`health <= 0.0f`) stops an active Railgun idle loop and clears `weaponLoopGain()`.

## Verification (Turn 38)
- Build `2280` (`Run-AudioHud.ps1 -Action build -Num 2280`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.27s` (`Exit=0`).
- Filtered CTest `2281` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.27 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 0.25s).
- Full CTest `2282` (no filter, 82 tests): `82/82` passed (`100%`, `20.61 sec`, `Exit=0`).

## Implemented (Turn 39)

### Audio (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.cpp`)
- Added `mineBeep`, `tsuOn`, and `tsuOff` fields to `HudAudioTriggers`.
- Updated `HudAudioDispatcher::diff()` to emit `kWeaponCueMineBeep` (`"weapon:mine:beep"`, gain `0.85f`), `kUiCueTsuOn` (`"ui:tsu_on"`, `AudioCueCategory::UiClick`, gain `0.7f`), and `kUiCueTsuOff` (`"ui:tsu_off"`, `AudioCueCategory::UiClick`, gain `0.7f`) when triggered.
- Updated `SoundRuntime::update()` to call `stopCallBoxLoop()` when `snapshot.vitals.health <= 0.0f`, matching Turn 38's `weaponLoop_` death teardown so no player-equipment standby hum continues after player death.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `HudAudioDispatcher` trigger checks in `testHudAudioBridge()` to cover `mineBeep`, `tsuOn`, and `tsuOff` (including `AudioCueCategory::UiClick` routing on `tsuOn`/`tsuOff`).
- Extended `testSoundRuntimeWeaponLoop()` to verify that player death (`health <= 0.0f`) stops an active CallBox standby loop and clears `callBoxLoopGain()`.

## Verification (Turn 39)
- Build `2283` (`Run-AudioHud.ps1 -Action build -Num 2283`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.19s` (`Exit=0`).
- Filtered CTest `2284` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.25 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.22s).
- Full CTest `2285` (no filter, 82 tests): `82/82` passed (`100%`, `20.77 sec`, `Exit=0`).

## Implemented (Turn 40)

### HUD & Audio Session (`Native/hud/hud_runtime.cpp`, `Native/audio/audio_hud_session.cpp`)
- Updated `HudRuntime::update()` to cancel active optics (`optics_.clearOptics()`), unequip the CallBox (`callBox_.unequip(&screens_)`, emitting `LoopStop` if calling), and clear `effective.callboxActive` when `snapshot.vitals.health <= 0.0f` so binocular/NVG/scope overlays and CallBox timers do not persist after player death.
- Updated `AudioHudSession::step()` to forward only `CallBoxAudioEventKind::LoopStop` events when `snapshot.vitals.health <= 0.0f`, preventing queued `LoopStart`/`Roar`/`Switch` events from restarting CallBox audio immediately after `SoundRuntime::update()` tears it down on death.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudRuntime()` to verify that player death clears optics, unequips the CallBox, hides `HudCallbox`, clears the optics overlay, and drains `LoopStop`.
- Extended `testAudioHudSession()` to verify that player death tears down an active CallBox loop and optics while refusing to start CallBox audio from a queued `callbox use` event.

## Verification (Turn 40)
- Build `2286` (`Run-AudioHud.ps1 -Action build -Num 2286`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.24s` (`Exit=0`).
- Filtered CTest `2287` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2288` (no filter, 82 tests): `82/82` passed (`100%`, `20.46 sec`, `Exit=0`).

## Implemented (Turn 41)

### Audio (`Native/audio/hud_audio_bridge.cpp`)
- Updated `HudAudioDispatcher::diff()` to gate alive-only player/weapon/UI diffs and triggers when `current.vitals.health <= 0.0f`:
  - Preserves the lethal `kPlayerCueDeath` transition (`previous_.vitals.health > 0.0f && current.vitals.health <= 0.0f`) and damage pain cues.
  - Suppresses weapon fire/reload/cock/powerup diffs, `callboxActive` UI clicks, `dryFireAttempt`, `footstep`, `tsuOn`, and `tsuOff` while dead.
  - Retains world/hazard cues (`boneCrunch`, `quicksand`, `mineBeep`, `mineExplosion`, `vortexClaim`) and resumes alive-only emission after respawn (`health > 0.0f`).

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Moved alive `tsuOn`/`tsuOff` trigger checks before player death in `testHudAudioBridge()`.
- Added explicit dead-state verification that weapon fire/reload, `callboxActive`, `dryFireAttempt`, `footstep`, and `tsuOn`/`tsuOff` are suppressed while `boneCrunch`, `quicksand`, `mineBeep`, `mineExplosion`, and `vortexClaim` still emit, and that respawning (`health = 100.0f`) resumes normal cue emission.

## Verification (Turn 41)
- Build `2289` (`Run-AudioHud.ps1 -Action build -Num 2289`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.62s` (`Exit=0`).
- Filtered CTest `2290` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.20s).
- Full CTest `2291` (no filter, 82 tests): `82/82` passed (`100%`, `20.19 sec`, `Exit=0`).

## Implemented (Turn 42)

### Audio (`Native/audio/hud_audio_bridge.cpp`, `Native/audio/sound_runtime.cpp`)
- Updated `HudAudioDispatcher::diff()` to guard snapshot edge diffs on `wasAlive = (previous_.vitals.health > 0.0f)`:
  - Suppresses phantom `kPlayerCuePain`/`kPlayerCueDeath` on further negative health deltas while already dead (e.g. `0.0f -> -10.0f`).
  - Re-baselines weapon/callbox edge diffs on respawn transitions (`previous_.vitals.health <= 0.0f && current.vitals.health > 0.0f`) while still firing explicit live triggers (`tsuOn`, etc.) on the respawn frame and resuming normal alive->alive diffing on subsequent frames.
- Updated `SoundRuntime::setSoundEnabled(false)` to reset `hudDispatcher_` so unmuting later re-baselines cleanly instead of emitting phantom fire/pain/reload edge cues against stale pre-mute state.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudAudioBridge()` to verify already-dead overkill suppression, respawn re-baselining (with live `tsuOn` trigger retained), and post-respawn reload diff resumption.
- Extended `testSoundRuntimeConsoleAndToggles()` to verify that muting (`sound 0`), updating with ammo/health drops, and unmuting (`sound 1`) emits no phantom edge cues on the first unmuted update.

## Verification (Turn 42)
- Build `2292` (`Run-AudioHud.ps1 -Action build -Num 2292`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.55s` (`Exit=0`).
- Filtered CTest `2293` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.20s).
- Full CTest `2294` (no filter, 82 tests): `82/82` passed (`100%`, `21.37 sec`, `Exit=0`).

## Implemented (Turn 43)

### HUD (`Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Routed `"loadscope"` (VAs `0x005F3E34`, `0x005F4134`, `0x005F46AC`) through `HudRuntime::executeConsoleCommand()` to `OpticsState::executeConsoleCommand()`, fixing silent failure when loading a weapon scope via `HudRuntime` or `AudioHudSession`.
- Routed `"set cl_scopeindex <index>"` (VA `0x005EEE38`) through `HudRuntime::executeConsoleCommand()` to `OpticsState::executeConsoleCommand()`, syncing screen state and returning `"cl_scopeindex=<n>"`.
- Updated the `HudRuntime::executeConsoleCommand()` header comment to include `loadscope`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudRuntime()` to verify `usescope 1` is rejected before `loadscope`, `loadscope` enables `usescope 1`, `set cl_scopeindex 2` updates `scopeIndex()` and returns `"cl_scopeindex=2"`, and `formatStatus()` reports `optics=Scope`.
- Extended `testAudioHudSession()` to verify `usescope 1` rejection before `loadscope`, `loadscope` routing, and `usescope 1` activation after `loadscope` (updating expected `consoleCommands` count from 6 to 8).

## Verification (Turn 43)
- Build `2297` (`Run-AudioHud.ps1 -Action build -Num 2297`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.07s` (`Exit=0`). (Run `2295` built; `2296` caught `optics=scope` vs `optics=Scope` casing in the new test assertion, fixed immediately.)
- Filtered CTest `2298` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.05s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.19s).
- Full CTest `2299` (no filter, 82 tests): `82/82` passed (`100%`, `21.17 sec`, `Exit=0`).

## Implemented (Turn 44)

### HUD (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`, `Native/hud/hud_callbox.hpp`, `Native/hud/hud_callbox.cpp`, `Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `"usenightvision [0|1]"` (VA `0x005EF5EC` in `_local_disasm/strings_gameplay.txt`) to `OpticsState::executeConsoleCommand()`, toggling `OpticsMode::NightVisionBinocs` via `setBinoc(on, on)`.
- Added `"usecallbox [0|1|on|off]"` (VA `0x005EF5C8`) to `CallBoxState::executeCommand()`, equipping/unequipping with `HudScreenState` sync.
- Added `kCvarClFov = "cl_fov"` (VA `0x005EEE5C`) and routed `usecallbox`, `usenightvision`, and `[set] cl_fov <deg>` through `HudRuntime::executeConsoleCommand()` (and therefore `AudioHudSession::executeConsoleCommand()`). `cl_fov` delegates to `OpticsState::setBaseFovDeg()` (clamping to `[10, 120]` and keeping `scopeFovDeg_ <= baseFovDeg_`) and returns `"cl_fov=<val>"`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudRuntime()` for `set cl_fov 80`, bare `cl_fov 65`, non-numeric `cl_fov` rejection, `usenightvision 1` / toggle-off, `usecallbox 1` / `0` / toggle-on, and invalid `usecallbox` argument rejection.
- Extended `testAudioHudSession()` for `cl_fov 75`, `usenightvision 1`, and `usecallbox 1` routing (updating expected `consoleCommands` count from 8 to 11).

## Verification (Turn 44)
- Build `2300` (`Run-AudioHud.ps1 -Action build -Num 2300`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `7.68s` (`Exit=0`).
- Filtered CTest `2301` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2302` (no filter, 82 tests): `82/82` passed (`100%`, `20.82 sec`, `Exit=0`).

## Implemented (Turn 45)

### HUD (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`, `Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `OpticsMode::ThermalOptics` grounded in `PrimalPrey.exe` strings (`"ThermalOptics"` at VA `0x005F4A28`/`0x005F4AB4`/`0x005F7EE4`/`0x005F7F44`/`0x005FAB88`, `"Thermal Optics"` at `0x005F7410`/`0x005FA170`, `"MiscTextures-thermal--24-0"` at `0x005FF810`) and verified STX stems `0140-thermal.stx` (`kThermalIconStem = "thermal"`) and `0183-thermal_optics.stx` (`kThermalOverlayStem = "thermal_optics"`) in `verify-1215/stx`.
- Added `OpticsState::setThermal(bool)` and `OpticsState::isThermalActive()`. `ThermalOptics` shares binocular-class screen sync, `ReticleMode::Binoculars`, and weapon-hiding rules (`showsWeapon() == false`), and emits `"optics_thermal_overlay"` using `kThermalOverlayStem` (tint and zoom factor marked `// PLACEHOLDER: pending PrimalPrey.exe parity`).
- Added `"usethermal [0|1|on|off]"` (VA `0x005EF5FC`) and `"unusescope"` (VA `0x005FAF88`) to `OpticsState::executeConsoleCommand()` and routed both through `HudRuntime::executeConsoleCommand()` (and thus `AudioHudSession::executeConsoleCommand()`).

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `"thermal"` and `"thermal_optics"` to the required STX stems checked by `audio_hud_corpus`.
- Extended `testHudOptics()` for `usethermal 1` / toggle-off / invalid arg rejection, `"optics_thermal_overlay"` using `kThermalOverlayStem`, and `unusescope` clearing active scope.
- Extended `testHudRuntime()` and `testAudioHudSession()` for `usethermal` and `unusescope` routing (updating `AudioHudSession` expected `consoleCommands` count from 11 to 13).

## Verification (Turn 45)
- Build `2305` (`Run-AudioHud.ps1 -Action build -Num 2305`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.98s` (`Exit=0`).
- Filtered CTest `2306` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.25 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 0.23s).
- Full CTest `2307` (no filter, 82 tests): `82/82` passed (`100%`, `20.84 sec`, `Exit=0`).

## Implemented (Turn 46)

### HUD (`Native/hud/hud_layout.hpp`, `Native/hud/hud_layout.cpp`, `Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `HudConfig::clLgunImage` (default `true`) and `kCvarClLgunImage = "cl_lgunimage"` grounded in `PrimalPrey.exe` `strings_gameplay.txt` (VA `0x005EEE24`). This completes all 7/7 `cl_*` HUD/optics cvars (`cl_hud`, `cl_ammostring`, `cl_huddepth`, `cl_showwind`, `cl_lgunimage`, `cl_scopeindex`, `cl_fov`).
- Gated emitting the `"hud_ammo_icon"` sprite in `computeHudLayout()` on `config.clLgunImage` while preserving numeric ammo digits and `cl_ammostring` text (exact weapon image placement marked `// PLACEHOLDER: pending PrimalPrey.exe parity`).
- Routed `[set] cl_lgunimage <0|1|on|off>` through `HudRuntime::executeConsoleCommand()` (and thus `AudioHudSession::executeConsoleCommand()`) and added `lgun=<0|1>` to `HudRuntime::formatStatus()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudRuntime()` for default `clLgunImage == true`, `set cl_lgunimage 0`, `formatStatus()` reporting `lgun=0`, suppressing `"hud_ammo_icon"` while keeping ammo digits, invalid argument rejection, and bare `cl_lgunimage 1` restoration.
- Extended `testAudioHudSession()` for `cl_lgunimage 0` routing (updating expected `consoleCommands` count from 13 to 14).

## Verification (Turn 46)
- Build `2308` (`Run-AudioHud.ps1 -Action build -Num 2308`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `10.34s` (`Exit=0`).
- Filtered CTest `2309` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2310` (no filter, 82 tests): `82/82` passed (`100%`, `20.51 sec`, `Exit=0`).

## Implemented (Turn 47)

### HUD & Audio Session (`Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`, `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `kCmdUseStasisMine = "usestasismine"` (VAs `0x005EF5D4`, `0x005FB1B4`) and `kCmdUseBait = "usebait"` (VAs `0x005EF5E4`, `0x005FB184`), completing all 6/6 `use*` equipment commands from `PrimalPrey.exe` `strings_gameplay.txt` (`usecallbox`, `usestasismine`, `usebait`, `usenightvision`, `usethermal`, `usebinoculars`).
- Added `EquipmentUseKind` (`StasisMine`, `Bait`), `equipmentUseKindName()`, `HudFrameOutput::equipmentUseEvents`, and `HudRuntimeStats::drainedEquipmentEvents`. `HudRuntime::executeConsoleCommand()` queues one-shot equipment uses (rejecting extra arguments) and returns `"equip=stasismine"` / `"equip=bait"`; `HudRuntime::update()` drains them when alive and drops them on player death (`health <= 0.0f`); `HudRuntime::reset()` clears pending uses.
- Updated `AudioHudSession::step()` to forward drained `EquipmentUseKind::StasisMine` events when alive through `playCueAt(..., kWeaponCueStasisMine, ...)` scaled by `AudioBus::Sfx` and `AreaLimitations::soundPct`, incrementing `forwardedEquipmentEvents` (reported as `forwardedEquip=` in `AudioHudSession::formatStatus()`). `usebait` has no dedicated `.wav` in `verify-1215/corpus/audio`, so it is drained cleanly without synthesizing audio.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testHudRuntime()` for `usestasismine`, `usebait`, extra-argument rejection, alive draining into `HudFrameOutput::equipmentUseEvents`, and clearing pending events on player death.
- Extended `testAudioHudSession()` to bind `ws-stasis-mine`, route `usestasismine` and `usebait` (updating expected `consoleCommands` count from 14 to 16), verify `forwardedEquipmentEvents == 1`, and verify `forwardedEquip=1` in `AudioHudSession::formatStatus()`.

## Verification (Turn 47)
- Build `2311` (`Run-AudioHud.ps1 -Action build -Num 2311`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.44s` (`Exit=0`).
- Filtered CTest `2312` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2313` (no filter, 82 tests): `82/82` passed (`100%`, `20.17 sec`, `Exit=0`).

## Implemented (Turn 48)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `kCvarAmbientAnimals = "ambientanimals"` (VA `0x005F04A4`), `kCvarAmbientAnimalsAlias = "ambient_animals"` (VA `0x005F4EAC`), `kMsgAmbientAnimalsOn = "Set ambient animals on."` (VA `0x005F9A6C`), and `kMsgAmbientAnimalsOff = "Set ambient animals off."` (VA `0x005F9AD4`) grounded in `PrimalPrey.exe` `strings_gameplay.txt`.
- Added `AmbientEmitter::isAmbientAnimal` (default `false`), `SoundRuntime::setAmbientAnimalsEnabled(bool)` / `ambientAnimalsEnabled()`, and `reset()` restoration (`true`). Disabling `ambientanimals` stops and suppresses only `isAmbientAnimal` emitters without muting SFX or general ambient loops.
- Routed `[set] ambientanimals <0|1|on|off>` and `[set] ambient_animals <0|1|on|off>` through `SoundRuntime::executeConsoleCommand()` (and thus `AudioHudSession::executeConsoleCommand()`).
- Added `ambi_anim=<0|1>` to `SoundRuntime::formatSoundStatus()` and `anim=<0|1>` to `SoundRuntime::formatSoundEmitters()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testSoundRuntime()` to verify `ambientanimals 0` stops/suppresses only `isAmbientAnimal` emitters while non-animal emitters keep playing, `SOUND SHOW` reports `ambi_anim=0`, `SHOWEMITTER` reports `anim=1`, and `set ambient_animals 1` resumes playback.
- Extended `testAudioHudSession()` to route `set ambientanimals 0` through `AudioHudSession` (updating expected `consoleCommands` count from 16 to 17).

## Verification (Turn 48)
- Build `2314` (`Run-AudioHud.ps1 -Action build -Num 2314`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.72s` (`Exit=0`).
- Filtered CTest `2315` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.28 sec`: `audio_hud_synthetic` 0.03s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.26s).
- Full CTest `2316` (no filter, 82 tests): `82/82` passed (`100%`, `20.06 sec`, `Exit=0`).

## Implemented (Turn 49)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `kKeyMapSound = "MapSound"` (VA `0x005F6224`), `kKeyMapSoundLoop = "MapSoundLoop"` (VA `0x005F64F0`), and `kMsgRegisterMapEmitterPrefix = "Registering map sound emitter "` (VA `0x005F6500`, `"%s"`) grounded in `PrimalPrey.exe` `strings_gameplay.txt`.
- Added `SoundRuntime::registerMapSoundEmitter(...)` to register positioned looping or periodic one-shot map emitters and emit the exact `"Registering map sound emitter <id>"` message.
- Added `SoundRuntime::loadMapSoundEmitters(configText, outLogs, outErrors)` with case-preserving/quote-aware tokenization to parse `MapSound` / `MapSoundLoop` entries (skipping blank lines and `#`/`;`/`//` comments, collecting malformed-line errors).
- Routed `mapsound` and `mapsoundloop` console commands through `SoundRuntime::executeConsoleCommand()` (and thus `AudioHudSession::executeConsoleCommand()`), reusing `loadMapSoundEmitters()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testSoundRuntime()` to verify empty-id/cue rejection, `loadMapSoundEmitters()` quote/case preservation, `MapSound` interval/animal parsing, `MapSoundLoop` loop/range/gain parsing, error collection on malformed lines, and `mapsound` / `mapsoundloop` console routing.
- Extended `testAudioHudSession()` to route `mapsoundloop Camp_Fire ...` through `AudioHudSession` (updating expected `consoleCommands` count from 17 to 18).

## Verification (Turn 49)
- Build `2317` (`Run-AudioHud.ps1 -Action build -Num 2317`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `4.72s` (`Exit=0`).
- Filtered CTest `2318` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.24 sec`: `audio_hud_synthetic` 0.04s, `audio_hud_wasapi_smoke` 0.03s, `audio_hud_corpus` 0.22s).
- Full CTest `2319` (no filter, 82 tests): `82/82` passed (`100%`, `20.17 sec`, `Exit=0`).

## Implemented (Turn 50)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants:
  - `kMsgErrorLoadingEmitterPrefix = "Error loading sound emitter "` (VAs `0x005FBCD0`, `0x005FBD38`, `0x005FBD58`, `"%s"`).
  - `kMsgAmbientSoundRegisteredPrefix = "Ambient sound registered ("` (VA `0x005FBEBC`, `"%d)"`).
  - `kMsgSoundRegisteredPrefix = "Sound registered - #"` (VA `0x005FBEDC`, `"%d (%s)"`).
  - `kMsgErrorLoadingSoundPrefix = "Error loading sound "` (VA `0x005FBEFC`, `"%d!"`).
  - `kMsgRegisterSoundFailedPrefix = "[SSound::RegisterSound(LPCSTR, LPCSTR)] Failed to load sound [ "` (VA `0x005FBCF0`, `"%s:%s ]"`).
- Updated `SoundRuntime::registerMapSoundEmitter()` and `loadMapSoundEmitters()` to emit `"Error loading sound emitter <id>"` (`0x005FBCD0`) on rejected/malformed entries.
- Added `SoundRuntime::loadMapSoundEmittersFromFile()`, `SoundRuntime::hasCueOrClip()`, and `SoundRuntime::auditEmitters()` (returning `EmitterAuditReport` with resolved/unresolved counts and authentic `PrimalPrey.exe` diagnostics).
- Routed case-preserving emitter lifecycle console commands through `SoundRuntime::executeConsoleCommand()`: `mapsoundactive <id> <0|1|on|off>`, `mapsoundremove <id>` / `mapsounddel <id>`, `mapsoundclear`, and `mapsoundcheck`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testSoundRuntimeConsoleAndToggles()` to verify `kMsgErrorLoadingEmitterPrefix` on empty id/cue and malformed lines, `loadMapSoundEmittersFromFile()` missing-path handling, `hasCueOrClip()`, `auditEmitters()` diagnostics on a dedicated `auditRt`, and `mapsoundcheck` / `mapsoundactive` / `mapsoundremove` / `mapsounddel` / `mapsoundclear` console commands.
- Extended `testAudioHudSession()` to route `mapsoundcheck` and `mapsoundremove Camp_Fire` (updating expected `consoleCommands` count from 18 to 20).

## Verification (Turn 50)
- Build `2322` (`Run-AudioHud.ps1 -Action build -Num 2322`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.15s` (`Exit=0`). (Earlier build `2320` passed in `5.13s`; test `2321` caught a test fixture stem mismatch `env_wind` vs `wind_loop` and `mapsoundclear` clearing `camp_wind`, fixed in `2322`.)
- Filtered CTest `2323` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.25 sec`: `audio_hud_synthetic` 0.05s, `audio_hud_wasapi_smoke` 0.02s, `audio_hud_corpus` 0.21s).
- Full CTest `2324` (no filter, 82 tests): `82/82` passed (`100%`, `19.80 sec`, `Exit=0`).

## Implemented (Turn 51)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants:
  - `kMsgStoppingSoundPrefix = "Stopping sound "` (VA `0x005FBE78`, `"%d"`).
  - `kMsgStopNotFoundPrefix = "[SSound::Stop] : Couldn't find buffer "` (VA `0x005FBE8C`, `"%d"`).
  - `kMsgSoundsPlayedPrefix = "Sounds played "` (VA `0x005FBF40`, `"%d"`).
  - `kMsgCreate3DBufferSwFallback = "[SSound::Create3DBuffer] : Hardware buffer failed - Creating in software..."` (VA `0x005FBF8C`).
  - `kMsgPlayingQueuedHeaderPrefix = "------Playing "` (VA `0x005FC0BC`, `"%d Qued sounds ---------"`).
  - `kMsgGetActualPathNoWavPrefix = "[SDinoSound::_GetActualPath] Sound file load ("` (VA `0x005FBD8C`, `"%s) failed [no wav found]"`).
- Added `SoundRuntimeStats::playedManualCues` and `SoundRuntimeStats::totalPlayedSounds()`.
- Added `SoundRuntime::stopSoundById()`, `SoundRuntime::playCueById()`, and `SoundRuntime::formatQueuedSounds()`.
- Routed `stopsound <id>`, `sound stop <id>`, `playsound <cueOrStem> [x y z] [gain] [loop]`, `sound play <cueOrStem> [x y z] [gain] [loop]`, `sound queued`, and `sound stats` through `SoundRuntime::executeConsoleCommand()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testSoundRuntimeConsoleAndToggles()` to verify `playCueById()` (missing stem `_GetActualPath` failure, 3D-disabled diagnostic, sound-disabled failure), `stopSoundById()` (active voice stop, missing handle error, sound-disabled failure), `formatQueuedSounds()` header matching `0x005FC0BC`, and console commands `sound queued`, `sound stats`, `stopsound <id>`, `sound stop <id>`, `playsound`, and `sound play`.

## Verification (Turn 51)
- Build `2330` (`Run-AudioHud.ps1 -Action build -Num 2330`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.05s` (`Exit=0`).
- Filtered CTest `2331` (`-Filter audio_hud`): `3/3` passed (`100%`, `0.23 sec`: `audio_hud_wasapi_smoke` 0.02s, `audio_hud_synthetic` 0.01s, `audio_hud_corpus` 0.21s).
- Full CTest `2332` (no filter, 82 tests): `82/82` passed (`100%`, `20.61 sec`, `Exit=0`).

## Implemented (Turn 52)

### Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `VoiceSnapshot` struct and `IAudioBackend::activeVoiceSnapshots()` (default empty; implemented in `SoftwareAudioMixer` sorted by handle and forwarded under `mixerMutex_` in `WasapiAudioBackend`).
- Added `AudioBank::totalPcmBytes()` summing decoded mono PCM16 payload bytes across loaded clips.
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants in `sound_runtime.hpp`:
  - `kMsgPlayingQueuedVolume = " Volume "` (VA `0x005FC11C`).
  - `kMsgPlayingQueuedDistance3D = " (3D) Distance "` (VA `0x005FC128`).
  - `kMsgSoundNotLoadedKb = " k] (not loaded ["` (VA `0x005FC1DC`).
  - `kMsgAmbientAnimalPrefix = "STAAmbientAnimal"` (VA `0x005FC234`, `"%d"`).
- Expanded `SoundRuntime::formatQueuedSounds()` to emit per-voice ` Volume `, ` (3D) Distance ` (when positional), `pan=`, and `[loop]` lines from `backend_.activeVoiceSnapshots()`.
- Added `SoundRuntime::formatSoundBankStatus()` (PCM KB + missing cue bindings formatted with ` k] (not loaded [`) and `SoundRuntime::formatAmbientAnimalName()`.
- Routed `sound list`, `sound bank`, `soundlist`, and `soundbank` through `SoundRuntime::executeConsoleCommand()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Verified `SoftwareAudioMixer::activeVoiceSnapshots()`, `AudioBank::totalPcmBytes()`, `formatQueuedSounds()` emitting ` Volume ` / omitting ` (3D) Distance ` when 3D sound is disabled and emitting ` (3D) Distance ` (`5.00`) when re-enabled, `sound list` / `soundbank` reporting PCM KB and missing cues with ` k] (not loaded [`, and `formatAmbientAnimalName(7) == "STAAmbientAnimal7"`.

## Verification (Turn 52)
- Build `2342` (`Run-AudioHud.ps1 -Action build -Num 2342`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.11s` (`Exit=0`). (Initial build `2340` passed in `10.39s`; filtered test `2341` caught the test asserting 3D metadata while `sound3DEnabled == false`, updated assertions and rebuilt as `2342`.)
- Full CTest `2343` (no filter, 82 tests): `82/82` passed (`100%`, `20.08 sec`, `Exit=0`).

## Implemented (Turn 53)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `sound` command help and `[SDinoSound::Initialize]` diagnostics:
  - `kMsgSoundCmdHelp` (`0x005F0770`), `kMsgSoundCmdShowHelp` (`0x005F07AC`), `kMsgSoundCmdShowEmitterHelp` (`0x005F07DB`).
  - `kMsgDinoSoundInitPrefix` (`0x005FB950`), `kMsgDinoSoundInitOff` (`0x005FB991`), `kMsgDinoSoundInitSelectedDriver` (`0x005FB9C4`), `kMsgDinoSoundInitDefaultDriver` (`0x005FBA0C`), `kMsgDinoSoundInitSunstorm3D` (`0x005FBAFC`), `kMsgDinoSoundInitMaxHwBuffers` (`0x005FBB50`), `kMsgDinoSoundInitFreeHwBuffers` (`0x005FBB90`), `kMsgDinoSoundInitMax3DHwBuffers` (`0x005FBBD0`), `kMsgDinoSoundInitFree3DHwBuffers` (`0x005FBC0C`).
- Added `SoundRuntime::formatSoundHelp()` and `SoundRuntime::formatSoundInitReport(driverName)` (hardware buffer counts marked `// PLACEHOLDER: pending PrimalPrey.exe parity` for the headless software mixer).
- Routed `sound`, `sound help`, `sound ?`, and `sound init [driverName]` through `SoundRuntime::executeConsoleCommand()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `sound`, `sound help`, `sound ?`, `sound init` (default driver + Sunstorm 3D + buffer lines), `sound init Primary Sound Driver` (case-preserved selected driver), and `sound init` when sound is disabled.

## Verification (Turn 53)
- Build `2350` (`Run-AudioHud.ps1 -Action build -Num 2350`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.22s` (`Exit=0`).
- Full CTest `2351` (no filter, 82 tests): `82/82` passed (`100%`, `20.90 sec`, `Exit=0`).

## Implemented (Turn 54)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `SDinoSound::Initialize` static 3D buffer counters, `SDXSound`, `SDXSoundBuffer::Cleanup`, and `SDXSound3DListener::Create`:
  - `kMsgDinoSoundInitMax3DHwStaticBuffers` (`0x005FBC4C`), `kMsgDinoSoundInitFree3DHwStaticBuffers` (`0x005FBC8C`).
  - `kMsgSoundBufferCleanupReleasePrefix` (`0x0060AE88`), `kMsgSoundBufferCleanupTotalsPrefix` (`0x0060AED8`).
  - `kMsgSoundCleanup` (`0x0060B04C`), `kMsgSoundCreateInitialized` (`0x0060B138`), `kMsgListener3DCreated` (`0x0060BB04`).
- Updated `SoundRuntime::formatSoundInitReport()` to include `[SDXSound::Create] : Sound Object Initialized.` and static 3D hardware buffer count lines (`// PLACEHOLDER: pending PrimalPrey.exe parity` for the headless software mixer).
- Added `SoundRuntime::formatSoundCleanupReport()` (reports per-clip `[SDXSoundBuffer::Cleanup] : Releasing Sound Buffer - <stem>.` and `[SDXSoundBuffer::Cleanup] : Buffers = N, Memory = B.` using `bank_.totalPcmBytes()`).
- Added `SoundRuntime::formatListenerStatus()` (reports `[SDXSound3DListener::Create] : 3D-Listener Created` with basis vectors, or `[SSound::_Create3DListener] : 3D Sound is disabled.` when `sound3d` is off).
- Routed `sound cleanup`, `sound reset`, and `sound listener` through `SoundRuntime::executeConsoleCommand()`, and updated `SoundRuntime::formatSoundHelp()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Updated `sound init` assertions for `[SDXSound::Create] : Sound Object Initialized.` and static 3D HW buffer lines.
- Added assertions covering `sound listener` (both enabled on a fresh `SoundRuntime` and disabled when `sound3d` is off) and `sound cleanup` (verifying buffer count and exact PCM byte total `256` for a 128-frame mono PCM16 clip).

## Verification (Turn 54)
- Build `2363` (`Run-AudioHud.ps1 -Action build -Num 2363`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.30s` (`Exit=0`). (Earlier build `2360` had a helper name typo `makeToneClip` → `makeConstClip`; build `2361` passed in `3.13s`; full CTest `2362` caught `sound listener` running after `runtime.setSound3DEnabled(false)` and was fixed by using a fresh `SoundRuntime`.)
- Full CTest `2364` (no filter, 82 tests): `82/82` passed (`100%`, `20.30 sec`, `Exit=0`).

## Implemented (Turn 55)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `SDXSound` driver enumeration, hardware 3D/card memory capability labels, and `SDXSoundBuffer::GetDuration`:
  - `kMsgSoundBufferDurationInvalid` (`0x0060AF10`), `kMsgSoundBufferDurationNoFormat` (`0x0060AF50`).
  - `kMsgSoundDriversEnumeratedPrefix` (`0x0060B2F0`), `kMsgSoundDriverNoDrivers` (`0x0060B314`), `kMsgSoundDriverModuleNotFoundPrefix` (`0x0060B348`), `kMsgSoundDoesDriverSupport3DHW` (`0x0060B384`), `kMsgSoundDriverFound` (`0x0060B3E4`).
  - `kMsgCapMaxHw3DAll` (`0x0060B568`), `kMsgCapMaxHw3DStatic` (`0x0060B584`), `kMsgCapMaxHw3DStreaming` (`0x0060B5A4`), `kMsgCapFreeHw3DAll` (`0x0060B5C4`), `kMsgCapFreeHw3DStatic` (`0x0060B5E0`), `kMsgCapFreeHw3DStreaming` (`0x0060B600`), `kMsgCapTotalSoundCardMem` (`0x0060B624`), `kMsgCapFreeSoundCardMem` (`0x0060B640`), `kMsgCapMaxFreeBlockSoundCardMem` (`0x0060B65C`).
- Added `SoundRuntime::formatSoundDriversReport()`, `SoundRuntime::findDriverIndexByModule()`, `SoundRuntime::formatSoundCapsReport()` (`// PLACEHOLDER: pending PrimalPrey.exe parity` for headless software mixer caps), and `SoundRuntime::formatBufferDuration()` (computes authentic duration from `AudioClip::pcm.size() / AudioClip::sampleRate`).
- Routed `sound drivers`, `sound driver <module>`, `sound caps`, and `sound duration <stem>` through `SoundRuntime::executeConsoleCommand()`, and updated `SoundRuntime::formatSoundHelp()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests covering `sound drivers` (enabled and disabled), `sound driver <module>` (enabled match, unknown module, and disabled), `sound caps`, and `sound duration <stem>` (authentic 1.000s duration for 22,050-frame 22,050 Hz clip and missing-buffer diagnostic).

## Verification (Turn 55)
- Build `2368` (`Run-AudioHud.ps1 -Action build -Num 2368`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `3.18s` (`Exit=0`). (Build `2365` caught `clip->samples` vs `clip->pcm`, fixed in `2366`; full CTest `2367` caught disabled-sound checks placed after `sound cleanup` which calls `reset()`, fixed in `2368`.)
- Full CTest `2369` (no filter, 82 tests): `82/82` passed (`100%`, `21.13 sec`, `Exit=0`).

## Implemented (Turn 56)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `SDXSound::Create`, `CreateEx`, `SetFormat`, `SDXSoundBuffer::Load`, `SDXSound3DListener::Create`, and `SSoundEmitter::GetSoundFilePath`:
  - `kMsgSoundBufferLoadNoObject` (`0x0060AE38`).
  - `kMsgSoundCreateFailed` (`0x0060B07C`), `kMsgSoundCreateCoopFailed` (`0x0060B0B8`), `kMsgSoundCreatePrimaryFailed` (`0x0060B0FC`), `kMsgSoundCreateExFailed` (`0x0060B168`), `kMsgSoundCreateExSetFormatFailed` (`0x0060B190`), `kMsgSoundSetFormat` (`0x0060B1BC`), `kMsgSoundPrimaryFormatMismatch` (`0x0060B244`).
  - `kMsgListener3DInvalidParams` (`0x0060BA5C`), `kMsgListener3DInterfaceMissing` (`0x0060BAB4`), `kMsgListener3DFailed` (`0x0060BB38`).
  - `kMsgSoundEmitterInvalidParams` (`0x0060BCA0`).
- Added `SoundRuntime::formatSoundFormatReport()` and `SoundRuntime::formatBufferInfo()`.
- Routed `sound format [<rate> <ch> <bits>]`, `sound buffer <stem>`, and `sound listener create` through `SoundRuntime::executeConsoleCommand()`, and updated `SoundRuntime::formatSoundHelp()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests covering `sound format` (matching default, mismatching request, disabled sound), `sound buffer <stem>` (loaded clip metadata with exact PCM byte count and duration, missing clip, disabled sound), and `sound listener create` (enabled and disabled sound).

## Verification (Turn 56)
- Build `2370` (`Run-AudioHud.ps1 -Action build -Num 2370`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.1s` (`Exit=0`).
- Full CTest `2371` (no filter, 82 tests): `82/82` passed (`100%`, `21.32 sec`, `Exit=0`).

## Implemented (Turn 57)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `SWave`:
  - `kMsgWaveOpenFailedPrefix` (`0x0060BDD8`).
  - `kMsgWaveGetFormatInvalid` (`0x0060BE90`), `kMsgWaveGetFormatNoWave` (`0x0060BED8`), `kMsgWaveGetFormatNoFmt` (`0x0060BF10`).
  - `kMsgWaveGetDataLengthInvalid` (`0x0060C084`), `kMsgWaveGetDataInvalid` (`0x0060C148`).
  - `kMsgWaveConvertAcmMetrics` (`0x0060C29C`), `kMsgWaveConvertOpenStream` (`0x0060C308`), `kMsgWaveConvertFailed` (`0x0060C3E8`).
- Added `SoundRuntime::formatWaveInfo()` reporting `SWave` format/data diagnostics (stem, `.wav` filename, rate, channels, 16-bit depth, frames, data byte length, and duration) or `kMsgWaveGetFormatInvalid` / `kMsgWaveGetDataLengthInvalid` when missing.
- Added `SoundRuntime::resolveEmitterSoundPath()` matching `SSoundEmitter::GetSoundFilePath` (`0x0060BCA0`) and `SDinoSound::_GetActualPath` (`0x005FBD8C`).
- Routed `sound wave <stem>` and `sound emitterpath <id>` through `SoundRuntime::executeConsoleCommand()`, and updated `SoundRuntime::formatSoundHelp()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests covering `sound wave <stem>` (loaded clip metadata and missing clip invalid-handle diagnostics) and `sound emitterpath <id>` (unknown emitter `Invalid Params`, resolved cue/clip to `<stem>.wav`, and unresolved emitter `_GetActualPath` missing-WAV diagnostic).

## Verification (Turn 57)
- Build `2372` (`Run-AudioHud.ps1 -Action build -Num 2372`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.17s` (`Exit=0`).
- Full CTest `2373` (no filter, 82 tests): `82/82` passed (`100%`, `20.78 sec`, `Exit=0`).

## Implemented (Turn 58)

### Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `SSound::Create3DBuffer` and DirectSound error reporting:
  - `kMsgCreate3DBufferFailed` (`0x005FBFD8`), `kMsgCreate3DBufferCanNotLoad` (`0x005FC024`), `kMsgCreate3DBufferNon3D` (`0x005FC058`).
  - `kMsgSoundUndefinedError` (`0x0060B814`).
- Added `SoundRuntime::format3DBufferInfo()` reporting `SDXSound3DBuffer` metadata (`range=400.0`, `max_dist=10000.0`, software fallback line) and authentic failure diagnostics when sound is disabled, 3D sound is disabled, or the clip is missing.
- Added `SoundRuntime::formatSoundError()` formatting `DS_OK (0)` or `Undefined DirectSound Error (<code>)` (`0x0060B814`).
- Routed `sound 3dbuffer <stem>` and `sound error [code]` through `SoundRuntime::executeConsoleCommand()`, and updated `SoundRuntime::formatSoundHelp()`.

### Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests covering `sound 3dbuffer <stem>` (loaded clip metadata + SW fallback, missing clip, 3D sound disabled, sound disabled) and `sound error [code]` (default `0` and non-zero `-1`).

## Verification (Turn 58)
- Build `2374` (`Run-AudioHud.ps1 -Action build -Num 2374`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.27s` (`Exit=0`).
- Full CTest `2375` (no filter, 82 tests): `82/82` passed (`100%`, `20.36 sec`, `Exit=0`).

## Implemented (Turn 59)

### 1. Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `PrimalPrey.exe` `strings_gameplay.txt` constants for `SDinoSound::Initialize` bit-depth failure, `SDinoSound::_GetActualPath` exception, and `SWave` format-length/data/ACM conversion diagnostics:
  - `kMsgDinoSoundInit8BitFailed` (`0x005FBA50`), `kMsgDinoSoundInit16BitFailed` (`0x005FBA90`), `kMsgGetActualPathExceptionPrefix` (`0x005FBDD8`).
  - `kMsgWaveGetFormatLengthInvalid` (`0x0060BF80`), `kMsgWaveGetFormatLengthNoFmt` (`0x0060C00C`), `kMsgWaveGetFormatLengthReadError` (`0x0060C048`).
  - `kMsgWaveGetDataInconsistent` (`0x0060C1F8`), `kMsgWaveGetDataAllocFailed` (`0x0060C234`), `kMsgWaveGetDataReadError` (`0x0060C268`).
  - `kMsgWaveConvertSuggestedFormat` (`0x0060C2D0`), `kMsgWaveConvertDriverDetails` (`0x0060C33C`), `kMsgWaveConvertStreamSize` (`0x0060C374`), `kMsgWaveConvertPrepareHeader` (`0x0060C3AC`), `kMsgWaveConvertUnprepareHeader` (`0x0060C41C`).
- Added `SoundRuntime::formatWaveLoadReport()` and `SoundRuntime::formatWaveConvertReport()`.
- Routed `sound waveload <stem>` and `sound waveconvert <stem>` through `SoundRuntime::executeConsoleCommand()`, and updated `SoundRuntime::formatSoundHelp()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests for `sound waveload <stem>` and `sound waveconvert <stem>` covering loaded clip, missing clip, zero-rate clip, empty PCM clip, and `sound help` listing.

## Verification (Turn 59)
- Build `2380` (`Run-AudioHud.ps1 -Action build -Num 2380`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.47s` (`Exit=0`).
- Full CTest `2381` (no filter, 82 tests): `82/82` passed (`100%`, `20.29 sec`, `Exit=0`).

## Implemented (Turn 60)

### 1. Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added the remaining 9 `PrimalPrey.exe` `strings_gameplay.txt` `SWave` resource and chunk diagnostics (completing all `SWave` strings in `strings_gameplay.txt`):
  - `kMsgWaveLoadFindResourceFailed` (`0x0060BE0C`), `kMsgWaveLoadResourceFailed` (`0x0060BE38`), `kMsgWaveLoadOpenResourceFailed` (`0x0060BE64`).
  - `kMsgWaveGetFormatReadError` (`0x0060BF48`), `kMsgWaveGetFormatLengthNoWave` (`0x0060BFD0`).
  - `kMsgWaveGetDataLengthNoWave` (`0x0060C0D0`), `kMsgWaveGetDataLengthNoFmt` (`0x0060C10C`).
  - `kMsgWaveGetDataNoWave` (`0x0060C190`), `kMsgWaveGetDataNoFmt` (`0x0060C1C4`).
- Added `SoundRuntime::formatWaveChunkReport()` reporting `RIFF`/`WAVE`/`fmt`/`data` chunk sizes for loaded clips and emitting authentic `SWave` missing-resource/chunk diagnostics on missing, zero-rate, or empty PCM clips.
- Routed `sound wavechunks <stem>` through `SoundRuntime::executeConsoleCommand()`, and added `WAVECHUNKS <stem>` to `SoundRuntime::formatSoundHelp()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests for `sound wavechunks <stem>` covering loaded clip chunk sizes (`RIFF=44136`, `WAVE=4`, `fmt=16`, `data=44100`), missing clip, zero-rate clip, empty PCM clip, and `sound help` listing.

## Verification (Turn 60)
- Build `2382` (`Run-AudioHud.ps1 -Action build -Num 2382`): built `PreyAudioHudTests.exe` and `PreyAudioWasapiSmoke.exe` (Release x64) cleanly in `5.32s` (`Exit=0`).
- Full CTest `2383` (no filter, 82 tests): `82/82` passed (`100%`, `20.33 sec`, `Exit=0`).

## Implemented (Turn 61)

### 1. Audio (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added the final duplicate `PrimalPrey.exe` `strings_gameplay.txt` `SSound::Create3DBuffer` VA citation (`0x005FC088`) alongside `0x005FC024` on `kMsgCreate3DBufferCanNotLoad`, completing 100% of bracketed `[SDinoSound*]`, `[SSound*]`, `[SDXSound*]`, and `[SWave*]` strings in `_local_disasm/strings_gameplay.txt`.
- Updated `SoundRuntime::format3DBufferInfo()` to return `kMsgCreate3DBufferCanNotLoad` when a loaded clip has `sampleRate == 0` or empty PCM data.
- Added `SoundRuntime::formatSpatialProbe(stem, distance, panX, outMessage)` computing headless 3D attenuation/panning gains, millibels (`linearToMillibels`), and `kSoundCreate3DBufferRange400` / `kSoundMaxDistance10000` range flags via `computeSpatialGains()`.
- Routed `sound probe <stem> <dist> [panX]` through `SoundRuntime::executeConsoleCommand()`, and added `PROBE <stem> <dist> [panX]` to `SoundRuntime::formatSoundHelp()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added unit tests for `sound 3dbuffer` on zero-rate and empty-PCM clips (`kMsgCreate3DBufferCanNotLoad`), `sound probe` (centered inside 3D range, right-panned beyond `400.0`, silent beyond `10000.0`, missing clip, negative distance, non-numeric distance), and `sound help` listing `PROBE <stem> <dist> [panX]`.

## Verification (Turn 61)
- Build `2385` (`Run-AudioHud.ps1 -Action build -Num 2385`): built `PreyAudioHudTests.exe` and other Release x64 targets cleanly in `2.57s` (`Exit=0`).
- Full CTest `2386` (no filter, 82 tests): `82/82` passed (`100%`, `20.69 sec`, `Exit=0`).

## Implemented (Turn 62)

### 1. HUD (`Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `HudRuntime` diagnostic formatters mirroring `SoundRuntime`:
  - `formatHelp()` listing HUD diagnostic subcommands.
  - `formatAnchors()` reporting active viewport size, `binocRes` (`hires`/`lowres`), and `screens.scr` anchor rectangles (`hudweapon` `0x005F1030`, `hudcallbox` `0x005F18E4`, `hudtime` `0x005F5418`, `binocinfo` `0x005F16B8`/`0x005F16E4`).
  - `formatFonts()` reporting `f_16` (`0x005F8B4C`) and `f_11` (`0x005F94AC`) fallback/glyph metrics, `config.font`, and STX catalog size.
  - `formatScreens()` reporting modal flag, command log size, and active layer targets across `hudweapon`, `hudcallbox`, `hud`, `binocinfo`, and `gameinfo`.
  - `formatOptics()` reporting `opticsModeName`, `scopeLoaded`, `scopeIndex`, `baseFov`/`scopeFov`/`effectiveFov`, `zoom`, `showWeapon`, and active target telemetry.
  - `formatSpriteInfo(stem, outMessage)` normalizing corpus filename prefixes via `HudSpriteCatalog::normalizeStxStem()` and reporting STX dimensions, regions, and alpha mask state.
- Routed `hud [status|help|anchors|fonts|screens|optics|sprite <stem>]` through `HudRuntime::executeConsoleCommand()` (and therefore `AudioHudSession::executeConsoleCommand()`), rejecting unknown subcommands and missing `<stem>` arguments.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testHudRuntimeDiagnostics()` covering `hud help`, bare `hud`, `hud status`, `hud anchors` (hires + lowres), `hud fonts`, `hud screens`, `hud optics`, `hud sprite` (corpus prefix normalization + missing stem), and invalid command rejection through `AudioHudSession::executeConsoleCommand()`.

## Verification (Turn 62)
- Build `2391` (`Run-AudioHud.ps1 -Action build -Num 2391`): built Release x64 targets including `PreyAudioHudTests.exe` cleanly in `3.15s` (`Exit=0`).
- Full CTest `2392` (no filter, 82 tests): `82/82` passed (`100%`, `20.94 sec`, `Exit=0`).

## Implemented (Turn 63)

### 1. HUD (`Native/hud/hud_layout.hpp`, `Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `HudSpriteCatalog::entries()` const accessor returning the sorted `std::map<std::string, HudSpriteMeta>`.
- Extended `HudRuntime` diagnostic formatters and console routing with:
  - `formatCallBox()` (`hud callbox`): reports `SDECallBox` (`0x005F1730`) phase (`inactive`/`stand`/`call`), equipped/calling flags, selected index/target count, elapsed/duration, pending audio events, and selected target (`dinoName`, `roarStem`, `lureRangeMeters`, `isSpecialGroup`).
  - `formatCrosshair()` (`hud crosshair`): reports `SDECrosshair` (`0x005C1B30`) `kSdeCrosshairModelScale` (`16.0`), `showWeapon`, raycast throttle/range (`250` ms / `1024.0`), 10-segment bar count, palette stride (`+3`), and active reticle stem.
  - `formatEquipment()` (`hud equipment`): reports `cl_huddepth`, `cl_lgunimage`, `cl_fov`, `tsu_key`, pending/drained equipment event counts, and queued `EquipmentUseKind` names.
  - `formatSprites(prefix)` (`hud sprites [prefix]`): deterministically lists STX catalog stems with optional case-insensitive prefix filter, dimensions, region count, and alpha flag.
- Updated `formatHelp()` to list `CALLBOX`, `CROSSHAIR`, `EQUIPMENT`, and `SPRITES [prefix]`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Expanded `testHudRuntimeDiagnostics()` to verify `hud callbox` (`phase=stand`, `0x005F1730`), `hud crosshair` (`modelScale=16.0`, `showWeapon=0`, `raycastMs=250`, `raycastRange=1024.0`, `segments=10`, `0x005C1B30`), `hud equipment` (`pending=2`, `queue=stasismine,bait`), `hud sprites` (all entries + prefix filter `tsu_`), updated `hud help`, and extra-argument rejection on `hud sprites a b`.

## Verification (Turn 63)
- Build `2393` (`Run-AudioHud.ps1 -Action build -Num 2393`): Release x64 built cleanly (`Exit=0`, `11.63s`).
- Full CTest `2394`: `81/82` passed; `audio_hud_synthetic` caught `"phase=idle"` vs authentic `callBoxPhaseName(CallBoxPhase::Idle)` returning `"stand"`. Fixed test assertion.
- Rebuild `2395` (`Run-AudioHud.ps1 -Action build -Num 2395`): Release x64 built cleanly (`Exit=0`, `3.13s`).
- Full CTest `2396` (no filter, 82 tests): `82/82` passed (`100%`, `20.91 sec`, `Exit=0`).

## Implemented (Turn 64)

### 1. HUD (`Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `HudRuntime::formatRadar()` (`hud radar`) reporting `cl_hud`, `showRadarDisc`, `range`, `cl_showwind`, `tsu_key`, and STX catalog readiness across `tsu`, `tsu_map`, `tsu_compass`, `tsu_beam`, `tsu_blip_player`, and `hud_compass` (listing any missing stems).
- Added `HudRuntime::formatStats()` (`hud stats`) reporting `updates`, `sprites`, `texts`, `drainedCallBox`, `drainedEquip`, and `commands`.
- Routed `hud radar` and `hud stats` in `HudRuntime::executeConsoleCommand()` and added `RADAR` and `STATS` to `HudRuntime::formatHelp()`.

### 2. Audio/HUD Session (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `AudioHudSession::formatStats()` and `AudioHudSession::formatHelp()`.
- Added case-insensitive, whitespace-trimmed `session [status|stats|help|?|reset]` command routing in `AudioHudSession::executeConsoleCommand()`, and reused `formatStats()` in `formatStatus()`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Expanded `testHudRuntimeDiagnostics()` to verify `hud radar`, `hud stats`, updated `hud help`, `session help`, `session ?`, `session stats`, `session status`, `session reset`, and invalid/extra-argument rejection for `session`.

## Verification (Turn 64)
- Build `2397` (`Run-AudioHud.ps1 -Action build -Num 2397`): Release x64 built cleanly (`Exit=0`, `4.96s`).
- Full CTest `2398` (no filter, 82 tests): `82/82` passed (`100%`, `20.70 sec`, `Exit=0`).

## Implemented (Turn 65)

### 1. HUD (`Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`)
- Added `HudRuntime::formatCvars()` (`hud cvars`) reporting all authentic `PrimalPrey.exe` HUD cvars with VAs (`cl_hud` `0x005EECFC`, `cl_ammostring` `0x005EED28`, `cl_huddepth` `0x005EED4C`, `cl_showwind` `0x005EEE04`, `cl_lgunimage` `0x005EEE24`, `cl_fov` `0x005EEE5C`, `cl_scopeindex` `0x005EEE38`, and `tsu_key`).
- Added `HudRuntime::formatAudit()` (`hud audit`) auditing core HUD STX stems (`tsu*`, `tsu_blip_dino` `0x005F2534`, `hud_compass`, `hud_icon_0..9`), `f_16`/`f_11` glyph counts, and active modal state.
- Routed `hud cvars` and `hud audit` in `HudRuntime::executeConsoleCommand()` and added `CVARS` and `AUDIT` to `HudRuntime::formatHelp()`.

### 2. Audio/HUD Session (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `AudioHudSession::formatAudit()` (`session audit`) combining `hud_.formatAudit()` with `sound_.auditCueCoverage()` and `sound_.auditEmitters()`.
- Routed `session audit` in `AudioHudSession::executeConsoleCommand()` and added `AUDIT` to `AudioHudSession::formatHelp()`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Expanded `testHudRuntimeDiagnostics()` to verify `hud cvars`, `hud audit`, `session audit`, updated `hud help` and `session help`, and extra-argument rejection (`hud cvars extra`, `hud audit extra`, `session audit extra`).

## Verification (Turn 65)
- Build `2399` (`Run-AudioHud.ps1 -Action build -Num 2399`): built Release x64 targets cleanly (`Exit=0`, `4.76s`).
- Full CTest `2400` (no filter, 82 tests): `82/82` passed (`100%`, `20.54 sec`, `Exit=0`).

## Implemented (Turn 66)

### 1. HUD (`Native/hud/hud_optics.cpp`)
- Updated `parseBoolInt()` to accept `"yes"` / `"no"` (case-insensitive) matching `SDECrosshair::vtable[2]` (`0x0044125C`, string `"yes"` at VA `0x005F1DB4` in `_local_disasm/disasm_gameplay.txt`), covering `setbinoc`, `setscope`, `usebinoculars`, `usenightvision`, `usethermal`, and `usescope`.

### 2. Audio (`Native/audio/audio_mixer.cpp`)
- Replaced the magic `0.001f` minimum-distance clamp in `computeSpatialGains()` with the disassembly-grounded constant `kSoundDistanceEpsilon001` (`0x005C1FC0`, xref `0x004C0271` `SDinoSound::vtable[0]`).

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions in `testSpatialAttenuationAndPan()` verifying `minDistance <= 0.0f` clamps to `kSoundDistanceEpsilon001` (inside epsilon keeps attenuation `1.0f`, past epsilon begins attenuating).
- Added assertions in `testHudOptics()` verifying `setbinoc yes`/`NO` and `setscope yes`/`no`.

## Verification (Turn 66)
- Build `2401` (`Run-AudioHud.ps1 -Action build -Num 2401`): built Release x64 targets cleanly (`Exit=0`, `5.02s`).
- Full CTest `2402` (no filter, 82 tests): `82/82` passed (`100%`, `21.01 sec`, `Exit=0`).

## Implemented (Turn 67)

### 1. Audio (`Native/audio/audio_mixer.cpp`)
- Extended `classifyWavStem()` so all 118 corpus `.wav` stems in `verify-1215/corpus/audio` classify into concrete `AudioCueCategory` buckets with 0 `Unknown` entries:
  - `bone crunch` / `bone_crunch` -> `DinoPain` (grounded in `PrimalPrey.exe` `strings_gameplay.txt` `PlayerSounds` entry at VA `0x005FAE10`).
  - `smalldino`, `dyno` (`DYNO`, `dynointro`) -> `DinoVocal`.
  - `frogs`, `jungle-animal`, `lava`, `swamp`, `vortex`, `quicksand` -> `AmbientLoop`.
  - `mouseover`, `transition-`, `tsu-` -> `UiClick`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added 16 synthetic `classifyWavStem()` assertions covering all newly mapped corpus stems (`bone crunch` VA `0x005FAE10`, `as-smalldino01`, `DYNO`, `dynointro`, `frogs01`, `jungle-animal01`, `lava`, `swamp`, `vortex1`, `claimvortex`, `player-in-quicksand`, `ms-mouseover`, `transition-in`, `transition-out`, `tsu-on`, `tsu-off`).
- Added corpus assertion in `runCorpusTests()` verifying `AudioBank` classifies all 118 corpus `.wav` files with `unknownCount == 0` (printing `AUDIO_CORPUS_UNKNOWN=0`).

## Verification (Turn 67)
- Build `2403` (`Run-AudioHud.ps1 -Action build -Num 2403`): built Release x64 targets cleanly (`Exit=0`, `4.37s`).
- Full CTest `2404` (no filter, 82 tests): `82/82` passed (`100%`, `20.89 sec`, `Exit=0`).

## Implemented (Turn 68)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added per-voice `playbackRate` (`kMinPlaybackRate = 0.25f`, `kMaxPlaybackRate = 4.0f`, default `1.0f`) at the end of `SpatialSoundParams` (preserving positional aggregate initialization compatibility).
- Added `paused` and `playbackRate` to `VoiceSnapshot`, plus virtual `IAudioBackend::setVoicePaused`, `isVoicePaused`, and `setVoicePlaybackRate` with default no-op implementations.
- Implemented pause/resume and live playback-rate scaling in `SoftwareAudioMixer` (pausing outputs silence while preserving `frameCursor`; `mixFloat()` multiplies the resampling step by clamped `playbackRate`) and forwarded all three under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND PAUSE <id>`, `SOUND RESUME <id>`, and `SOUND RATE <id> <rate>` console commands in `SoundRuntime::executeConsoleCommand()` and documented them in `formatSoundHelp()`.
- Updated `SoundRuntime::formatQueuedSounds()` to display `[paused]` and `rate=<r>` when a voice deviates from `1.0f` beyond `kSoundDistanceEpsilon001` (`0x005C1FC0`).

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoicePauseAndPlaybackRate()` covering `NullAudioBackend` no-ops, `2.0x` cursor advance, `[kMinPlaybackRate, kMaxPlaybackRate]` clamping, silent pause preserving `frameCursor`, resume from exact cursor, and `SoundRuntime` `sound pause` / `sound resume` / `sound rate` / `sound queued` commands and error handling.

## Verification (Turn 68)
- Build `2408` (`Run-AudioHud.ps1 -Action build -Num 2408`): built Release x64 targets cleanly (`Exit=0`, `10.84s`).
- Full CTest `2409` (no filter, 82 tests): `82/82` passed (`100%`, `20.77 sec`, `Exit=0`).

## Implemented (Turn 69)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added `sampleRate` to `VoiceSnapshot` so diagnostics can compute playback position and duration directly from voice snapshots.
- Added virtual `IAudioBackend::setVoicePositionSec`, `voicePositionSec`, and `voiceDurationSec` with default no-op implementations.
- Implemented seeking and position/duration queries in `SoftwareAudioMixer` (rejects non-finite targets, clamps negative targets to `0.0s`, wraps looping voices modulo clip length, clamps non-looping voices to the last frame) and forwarded all three under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND SEEK <id> <sec>` and `SOUND INFO <id>` console commands in `SoundRuntime::executeConsoleCommand()` and updated `formatSoundHelp()`.
- Updated `SoundRuntime::formatQueuedSounds()` to emit `pos=<pos>/<dur>s` when `sampleRate` and `totalFrames` are available.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoiceSeekAndInfo()` covering `NullAudioBackend` no-ops, `SoftwareAudioMixer` duration/position advance, forward/backward/negative/past-end clamping, looping wrap-around, `NaN`/`kInvalidVoice` rejection, `VoiceSnapshot::sampleRate`, and `SoundRuntime` `sound seek` / `sound info` / `sound queued` commands and error handling.

## Verification (Turn 69)
- Build `2410` (`Run-AudioHud.ps1 -Action build -Num 2410`): built Release x64 targets cleanly (`Exit=0`, `11.34s`).
- Full CTest `2411` (no filter, 82 tests): `82/82` passed (`100%`, `21.60 sec`, `Exit=0`).

## Implemented (Turn 70)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setVoiceGain`, `voiceGain`, `setVoiceLoop`, and `isVoiceLooping` with default no-op implementations.
- Implemented per-voice gain (`[0.0..2.0]` clamping, rejects non-finite values and `kInvalidVoice`, refreshes cached spatial gains immediately) and live loop toggling in `SoftwareAudioMixer`, and forwarded all four under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND GAIN <id> <gain>` and `SOUND LOOP <id> <on|off>` console commands in `SoundRuntime::executeConsoleCommand()` and updated `formatSoundHelp()`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoiceGainAndLoop()` covering `NullAudioBackend` no-ops, `SoftwareAudioMixer` linear gain scaling, clamping, `NaN`/`kInvalidVoice` rejection, `VoiceSnapshot` updates, disabling/enabling loop on live voices, and `SoundRuntime` `sound gain` / `sound loop` commands and error handling.

## Verification (Turn 70)
- Build `2412` (`Run-AudioHud.ps1 -Action build -Num 2412`): built Release x64 targets cleanly (`Exit=0`, `11.73s`).
- Full CTest `2413` (no filter, 82 tests): `82/82` passed (`100%`, `22.20 sec`, `Exit=0`).

## Implemented (Turn 71)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::fadeVoiceGain(handle, targetGain, durationSec, stopAtEnd)` and `isVoiceFading(handle)` with default no-op implementations, plus `VoiceSnapshot::fading`.
- Implemented per-sample linear gain ramping in `SoftwareAudioMixer::mixFloat` (rejects `kInvalidVoice`, non-finite values, and negative durations; clamps target gain to `[0.0..2.0]`; zero-duration applies/stops immediately; `setVoiceGain` cancels active fades; `stopAtEnd=true` deactivates the voice on completion). Forwarded both methods under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND FADE <id> <gain> <sec> [stop]` console command in `SoundRuntime::executeConsoleCommand()`, updated `formatSoundHelp()`, and added `[fading]` flag to `SOUND INFO <id>`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoiceFade()` covering `NullAudioBackend` no-ops, input validation, fade-up energy increase, `VoiceSnapshot::fading`, fade cancellation via `setVoiceGain`, fade-out with `stopAtEnd`, zero-duration immediate fade/stop, and `SoundRuntime` `sound fade` / `sound info [fading]` / `sound help` commands and error handling.

## Verification (Turn 71)
- Build `2415` (`Run-AudioHud.ps1 -Action build -Num 2415`): built Release x64 targets cleanly (`Exit=0`, `3.45s`).
- Full CTest `2416` (no filter, 82 tests): `82/82` passed (`100%`, `20.87 sec`, `Exit=0`).

## Implemented (Turn 72)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setVoicePosition(handle, position)`, `voicePosition(handle)`, and `setVoicePositional(handle, positional)` with default no-op implementations, plus `VoiceSnapshot::position`.
- Implemented live 3D position and positional-mode updates in `SoftwareAudioMixer` (rejects `kInvalidVoice`, non-finite coordinates, and unknown handles; immediately recomputes `cachedGains` via `computeSpatialGains`). Forwarded all three methods under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND POS <id> <x> <y> <z>` and `SOUND 3D <id> <on|off>` console commands in `SoundRuntime::executeConsoleCommand()`, updated `formatSoundHelp()`, and emitted `xyz=(x,y,z)` for positional voices in `SOUND INFO <id>`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoicePosition()` covering `NullAudioBackend` no-ops, input validation, panning left→right on live voices, distance attenuation beyond `maxDistance`, toggling 2D/3D mode via `setVoicePositional`, `VoiceSnapshot::position`, and `SoundRuntime` `sound pos` / `sound 3d` / `sound info xyz` / `sound help` commands and error handling.

## Verification (Turn 72)
- Build `2417` (`Run-AudioHud.ps1 -Action build -Num 2417`): built Release x64 targets cleanly (`Exit=0`, `11.61s`).
- Full CTest `2418` (no filter, 82 tests): `82/82` passed (`100%`, `21.12 sec`, `Exit=0`).

## Implemented (Turn 73)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setVoiceRange(handle, minDistance, maxDistance, rolloffFactor)`, `voiceMinDistance(handle)`, `voiceMaxDistance(handle)`, and `voiceRolloffFactor(handle)` with default no-op implementations, plus `VoiceSnapshot::minDistance`, `VoiceSnapshot::maxDistance`, and `VoiceSnapshot::rolloffFactor`.
- Implemented live 3D attenuation range and rolloff updates in `SoftwareAudioMixer` (rejects `kInvalidVoice`, non-finite values, `minDistance < 0`, `maxDistance <= minDistance`, `rolloffFactor < 0`, and unknown handles; immediately recomputes `cachedGains` via `computeSpatialGains`). Forwarded all four methods under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND RANGE <id> <min> <max> [rolloff]` console command in `SoundRuntime::executeConsoleCommand()`, updated `formatSoundHelp()`, and emitted `range=(min..max,r=rolloff)` for positional voices in `SOUND INFO <id>`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoiceRange()` covering `NullAudioBackend` no-ops, input validation, live attenuation silence when shrinking `maxDistance`, loudness boost when expanding `minDistance`, `VoiceSnapshot` range fields, and `SoundRuntime` `sound range` / `sound info range` / `sound help` commands and error handling.

## Verification (Turn 73)
- Build `2420` (`Run-AudioHud.ps1 -Action build -Num 2420`): built Release x64 targets cleanly (`Exit=0`, `3.6s`).
- Full CTest `2421` (no filter, 82 tests): `82/82` passed (`100%`, `23.50 sec`, `Exit=0`).

## Implemented (Turn 74)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::voicePlaybackRate(handle)`, `isVoicePositional(handle)`, and `stopStem(stem)` with default no-op implementations.
- Implemented all three in `SoftwareAudioMixer` (case-insensitive stem matching for `stopStem`, rejecting non-finite rates in `setVoicePlaybackRate` via `std::isfinite`). Forwarded all three under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Extended `SOUND STOP [id|stem]` to stop all active voices matching a non-numeric stem (case-insensitive) and report the stopped count.
- Extended `SOUND PAUSE <id|all>` and `SOUND RESUME <id|all>` to support bulk pause/resume of all active voices.
- Updated `formatSoundHelp()` entries for `STOP`, `PAUSE`, and `RESUME`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testVoiceQueriesAndBulkControls()` covering `NullAudioBackend` defaults, `voicePlaybackRate`, NaN/Inf rejection in `setVoicePlaybackRate`, `isVoicePositional`, case-insensitive `stopStem`, and `SoundRuntime` `sound stop <stem>`, `sound pause all`, `sound resume all`, and `sound help`.

## Verification (Turn 74)
- Build `2423` (`Run-AudioHud.ps1 -Action build -Num 2423`): built Release x64 targets cleanly (`Exit=0`, `5.04s`).
- Full CTest `2424` (no filter, 82 tests): `82/82` passed (`100%`, `24.43 sec`, `Exit=0`).

## Implemented (Turn 75)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setStemPaused(stem, paused)`, `fadeStem(stem, targetGain, durationSec, stopAtEnd)`, and `fadeAllVoices(targetGain, durationSec, stopAtEnd)` with default no-op implementations returning `0`.
- Implemented all three in `SoftwareAudioMixer` (case-insensitive stem matching, rejecting empty stems, non-finite targets/durations, and negative durations; supporting zero-duration immediate apply/`stopAtEnd`). Forwarded all three under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Extended `SOUND PAUSE <id|all|stem>` and `SOUND RESUME <id|all|stem>` to pause/resume all active voices matching a non-numeric stem (case-insensitive).
- Extended `SOUND FADE <id|all|stem> <gain> <sec> [stop]` to fade all active voices or all active voices matching a stem (case-insensitive).
- Updated `formatSoundHelp()` entries for `PAUSE`, `RESUME`, and `FADE`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testStemFadeAndPause()` covering `NullAudioBackend` defaults, `setStemPaused`, `fadeStem`, `fadeAllVoices` (case-insensitive matching, validation, zero-duration apply/`stopAtEnd`), and `SoundRuntime` `sound pause <stem>`, `sound resume <stem>`, `sound fade <stem>`, `sound fade all ... stop`, and `sound help`.
- Updated `sound help` assertions in `testVoiceFade()` and `testVoiceQueriesAndBulkControls()`.

## Verification (Turn 75)
- Build `2427` (`Run-AudioHud.ps1 -Action build -Num 2427`): built Release x64 targets cleanly (`Exit=0`, `3.58s`). (Initial build `2425` succeeded in `12.02s`; test `2426` passed `81/82` and caught the old `FADE <id> <gain> <sec> [stop]` assertion in `testVoiceFade()`, fixed in `2427`.)
- Full CTest `2428` (no filter, 82 tests): `82/82` passed (`100%`, `21.52 sec`, `Exit=0`).

## Implemented (Turn 76)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setAllVoicesPaused(paused)`, `activeStemCount(stem)`, `setStemGain(stem, gain)`, and `setStemPlaybackRate(stem, rate)` with default no-op implementations returning `0`.
- Implemented all four in `SoftwareAudioMixer` (case-insensitive stem matching, rejecting empty stems and non-finite values, clamping gain to `[0.0..2.0]` and playback rate to `[kMinPlaybackRate, kMaxPlaybackRate]`, and cancelling active fades on `setStemGain`). Forwarded all four under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Updated `SOUND PAUSE all` / `SOUND RESUME all` to call `backend_.setAllVoicesPaused(pauseFlag)` directly without allocating voice snapshots.
- Extended `SOUND GAIN <id|stem> <gain>` and `SOUND RATE <id|stem> <rate>` to support non-numeric stem targets (case-insensitive).
- Updated `formatSoundHelp()` entries for `RATE` and `GAIN`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testStemGainRateAndPauseAll()` covering `NullAudioBackend` defaults, `activeStemCount`, `setAllVoicesPaused`, `setStemGain` (validation, clamping, fade cancellation), `setStemPlaybackRate` (validation, clamping), and `SoundRuntime` `sound gain <stem>`, `sound rate <stem>`, and `sound help`.

## Verification (Turn 76)
- Build `2429` (`Run-AudioHud.ps1 -Action build -Num 2429`): built Release x64 targets cleanly (`Exit=0`, `12.02s`).
- Full CTest `2430` (no filter, 82 tests): `82/82` passed (`100%`, `20.38 sec`, `Exit=0`).

## Implemented (Turn 77)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setStemLoop(stem, loop)`, `setStemPositional(stem, positional)`, and `setStemRange(stem, minDistance, maxDistance, rolloffFactor)` with default no-op implementations returning `0`.
- Implemented all three in `SoftwareAudioMixer` (case-insensitive stem matching, rejecting empty stems, non-finite values, negative `minDistance`/`rolloffFactor`, and `maxDistance <= minDistance`, and recomputing spatial gains for `setStemPositional` and `setStemRange`). Forwarded all three under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Extended `SOUND LOOP <id|stem> <on|off>`, `SOUND 3D <id|stem> <on|off>`, and `SOUND RANGE <id|stem> <min> <max> [rolloff]` to support non-numeric stem targets (case-insensitive).
- Updated `formatSoundHelp()` entries for `LOOP`, `3D`, and `RANGE`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testStemLoopPositionalAndRange()` covering `NullAudioBackend` defaults, `setStemLoop`, `setStemPositional`, `setStemRange` (case-insensitive matching and invalid range rejection), and `SoundRuntime` `sound loop <stem>`, `sound 3d <stem>`, `sound range <stem>`, and `sound help`.
- Updated `sound help` assertions for `3D <id|stem> <on|off>` and `RANGE <id|stem> <min> <max> [rolloff]` in `testVoicePosition()` and `testVoiceRange()`.

## Verification (Turn 77)
- Build `2433` (`Run-AudioHud.ps1 -Action build -Num 2433`): built Release x64 targets cleanly (`Exit=0`, `3.59s`). (Initial build `2431` succeeded in `11.8s`; test `2432` passed `81/82` and caught the two old `sound help` assertions in `testVoicePosition()` and `testVoiceRange()`, fixed in `2433`.)
- Full CTest `2434` (no filter, 82 tests): `82/82` passed (`100%`, `20.86 sec`, `Exit=0`).

## Implemented (Turn 78)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setStemPosition(stem, position)` and `setStemPositionSec(stem, seconds)` with default no-op implementations returning `0`.
- Implemented both in `SoftwareAudioMixer` (case-insensitive stem matching, empty/non-finite input rejection, immediate spatial gain refresh for `setStemPosition`, and non-looping clamp / looping modulo wrap for `setStemPositionSec`). Forwarded both under `mixerMutex_` in `WasapiAudioBackend`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Extended `SOUND POS <id|stem> <x> <y> <z>` and `SOUND SEEK <id|stem> <sec>` to support non-numeric stem targets (case-insensitive), completing stem-target symmetry across live voice controls.
- Updated `formatSoundHelp()` entries for `POS` and `SEEK`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testStemPositionAndSeek()` covering `NullAudioBackend` defaults, `setStemPosition` (validation, case-insensitive matching), `setStemPositionSec` (validation, non-looping clamp, looping wrap), and `SoundRuntime` `sound pos <stem>`, `sound seek <stem>`, and `sound help`.
- Updated the `POS` help assertion in `testVoicePosition()`.

## Verification (Turn 78)
- Build `2442` (`Run-AudioHud.ps1 -Action build -Num 2442`): built Release x64 targets cleanly (`Exit=0`, `3.73s`). (Initial build `2441` caught `approxEqual` vs `near` helper name in the new test, fixed before `2442`.)
- Full CTest `2443` (no filter, 82 tests): `82/82` passed (`100%`, `21.64 sec`, `Exit=0`).

## Implemented (Turn 79)

### 1. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Extended `SOUND INFO <id|all|stem>` to support `all` and case-insensitive `<stem>` targets in addition to numeric voice handles `<id>`, completing full target symmetry across all live voice commands.
- Extracted an inline `formatSnapshot` lambda inside the `SOUND INFO` handler so single-handle, stem-filtered, and `all` dumps share the exact formatting without duplicating logic.
- Returns `kMsgStopNoSounds` when `sound info all` is invoked with no active voices, and `kMsgStopNotFoundPrefix + <stem>` when no voices match a stem target.
- Updated `formatSoundHelp()` to document `INFO <id|all|stem>`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testSoundInfoStemAndAll()` covering `sound info all` while idle, case-insensitive `sound info <stem>` matching multiple voices while excluding others, unknown stem rejection, `sound info all` multi-line output, and `sound help` documentation for `INFO <id|all|stem>`.

## Verification (Turn 79)
- Build `2444` (`Run-AudioHud.ps1 -Action build -Num 2444`): built Release x64 targets cleanly (`Exit=0`, `5.95s`).
- Full CTest `2445` (no filter, 82 tests): `82/82` passed (`100%`, `20.87 sec`, `Exit=0`).

## Implemented (Turn 80)

### 1. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Extended `SOUND STOP [id|all|stem]`, `SOUND RATE <id|all|stem> <rate>`, `SOUND GAIN <id|all|stem> <gain>`, `SOUND LOOP <id|all|stem> <on|off>`, `SOUND POS <id|all|stem> <x> <y> <z>`, `SOUND 3D <id|all|stem> <on|off>`, `SOUND RANGE <id|all|stem> <min> <max> [rolloff]`, and `SOUND SEEK <id|all|stem> <sec>` to support `all` targets alongside `<id>` and case-insensitive `<stem>`.
- Completes full `<id|all|stem>` target symmetry across all 12 live voice commands (`STOP`, `PAUSE`, `RESUME`, `RATE`, `GAIN`, `FADE`, `LOOP`, `POS`, `3D`, `RANGE`, `SEEK`, and `INFO`).
- `SOUND STOP all` delegates to `stopAllSounds(outMessage)`. The other 7 commands iterate `backend_.activeVoiceSnapshots()` and return `kMsgStopNoSounds` (`false`) when no voices are active, matching `SOUND INFO all`.
- Updated `formatSoundHelp()` to document `[id|all|stem]` / `<id|all|stem>` for all 8 newly extended commands.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Updated `sound help` assertions in existing tests for `STOP`, `RATE`, `GAIN`, `LOOP`, `POS`, `3D`, `RANGE`, and `SEEK`.
- Added `testSoundAllTargetSymmetry()` covering idle `kMsgStopNoSounds` responses, live bulk updates across two active voices with snapshot verification, invalid `sound range all` rejection, `sound stop all`, and `sound help` documentation.

## Verification (Turn 80)
- Build `2446` (`Run-AudioHud.ps1 -Action build -Num 2446`): built Release x64 targets cleanly (`Exit=0`, `5.85s`).
- Full CTest `2447` (no filter, 82 tests): `82/82` passed (`100%`, `21.08 sec`, `Exit=0`).

## Implemented (Turn 81)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setMuted(bool)` and `isMuted() const` with default no-op / `false` implementations.
- Implemented both on `NullAudioBackend`, `SoftwareAudioMixer` (non-destructive output mute that zeroes mixed samples in `mixFloat` while keeping active voices and fades advancing in sync and preserving `masterGain()`), and `WasapiAudioBackend` (forwarded under `mixerMutex_` and preserved across `initialize()` mixer re-creation).

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND MUTE [on|off|toggle]` (no-arg toggles, accepts `on`/`off`/`1`/`0`/`true`/`false`/`toggle`, rejects invalid tokens) and `SOUND MASTER [gain]` (no-arg reports gain and `[muted]` state, numeric arg >= 0 updates `backend_.setMasterGain()`).
- Updated `formatSoundHelp()` to document `MUTE [on|off|toggle]` and `MASTER [gain]`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testOutputMuteAndMasterGain()` covering `NullAudioBackend` and `WasapiAudioBackend` mute forwarding, `SoftwareAudioMixer` non-destructive mute silence + cursor advancement + unmute signal restore + preserved `masterGain()`, `SoundRuntime` `sound mute` / `sound master` command handling and validation, and `sound help` documentation.

## Verification (Turn 81)
- Build `2448` (`Run-AudioHud.ps1 -Action build -Num 2448`): built Release x64 targets cleanly (`Exit=0`, `12.02s`).
- Full CTest `2449` (no filter, 82 tests): `82/82` passed (`100%`, `21.86 sec`, `Exit=0`).


## Implemented (Turn 82)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added `OutputMeterSnapshot` (`peakLeft`, `peakRight`, `rmsLeft`, `rmsRight`, `mixedFrames`, `clippedSamples`) and virtual `IAudioBackend::outputMeter() const` / `resetOutputMeter()` with default no-op / zero implementations.
- Implemented telemetry tracking inside `SoftwareAudioMixer::mixFloat()` (pre-clamp clip counting, held L/R peaks, per-block L/R RMS, and `mixedFrames` advancing even while muted with zero block RMS).
- Forwarded `outputMeter()` and `resetOutputMeter()` on `WasapiAudioBackend` under `mixerMutex_`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND METER [reset]` console command (no-arg reports peak/RMS/frames/clipped; `reset` clears telemetry; invalid tokens return usage error).
- Updated `formatSoundHelp()` to document `METER [reset]`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testOutputMetering()` covering `NullAudioBackend`, `WasapiAudioBackend`, `SoftwareAudioMixer` normal/muted/clipped blocks and reset behavior, `SoundRuntime` `sound meter` / `sound meter reset` handling and validation, and `sound help` documentation.

## Verification (Turn 82)
- Build `2451` (`Run-AudioHud.ps1 -Action build -Num 2451`): built Release x64 targets cleanly (`Exit=0`, `3.64s`).
- Full CTest `2452` (no filter, 82 tests): `82/82` passed (`100%`, `20.33 sec`, `Exit=0`).



## Implemented (Turn 83)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added `OutputLimiterMode` (`HardClip`, `SoftClip`), `outputLimiterModeName()`, and virtual `IAudioBackend::setLimiterMode(OutputLimiterMode)` / `limiterMode() const` with default no-op / `HardClip` implementations.
- Implemented mode storage on `NullAudioBackend` and `SoftwareAudioMixer` (`mixFloat()` applies strict `[-1.0f, 1.0f]` clamping for `HardClip` and smooth `std::tanh` saturation clamped to `[-1.0f, 1.0f]` for `SoftClip`, while still counting pre-limit overdriven samples in `clippedSamples`).
- Forwarded `setLimiterMode()` / `limiterMode()` on `WasapiAudioBackend` under `mixerMutex_`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND LIMITER [hard|soft|clip|tanh|toggle]` console command (no-arg reports current mode; `hard`/`clip` selects `HardClip`, `soft`/`tanh` selects `SoftClip`, `toggle` flips modes; invalid tokens return usage error).
- Updated `formatSoundHelp()` to document `LIMITER [hard|soft|clip|tanh|toggle]`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testOutputLimiter()` covering `outputLimiterModeName()`, `NullAudioBackend`, `WasapiAudioBackend` forwarding, `SoftwareAudioMixer` `HardClip` vs `SoftClip` saturation/peak/overdrive telemetry/silence preservation, `SoundRuntime` `sound limiter` command handling and validation, and `sound help` documentation.

## Verification (Turn 83)
- Build `2453` (`Run-AudioHud.ps1 -Action build -Num 2453`): built Release x64 targets cleanly (`Exit=0`, `12.28s`).
- CTest `2454`: `81/82` passed; fixed non-positional expected reference value in `testOutputLimiter()`.
- Rebuild `2455` (`Run-AudioHud.ps1 -Action build -Num 2455`): built Release x64 targets cleanly (`Exit=0`, `3.61s`).
- Full CTest `2456` (no filter, 82 tests): `82/82` passed (`100%`, `21.12 sec`, `Exit=0`).


## Implemented (Turn 84)

### 1. Audio (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/wasapi_backend.hpp`, `Native/audio/wasapi_backend.cpp`)
- Added virtual `IAudioBackend::setOutputBalance(float)` / `outputBalance() const` (unity-at-center linear stereo balance clamped to `[-1.0f, 1.0f]`, ignoring non-finite values) and `setOutputMono(bool)` / `isOutputMono() const` (stereo-to-mono folddown applied before balance and limiting).
- Implemented on `NullAudioBackend` and `SoftwareAudioMixer::mixFloat()`. When `outputMono_` is false and `outputBalance_` is `0.0f`, output stays bit-identical to prior behavior.
- Forwarded all four methods on `WasapiAudioBackend` under `mixerMutex_`.

### 2. Diagnostics (`Native/audio/sound_runtime.cpp`)
- Added `SOUND BALANCE [center|-1.0..1.0]` and `SOUND MONO [on|off|toggle]` console commands with range/token validation.
- Updated `formatSoundHelp()` to document `BALANCE` and `MONO`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testOutputBalanceAndMono()` covering `NullAudioBackend` clamping/non-finite handling, `WasapiAudioBackend` forwarding, `SoftwareAudioMixer` center / `-1.0` / `+1.0` / `+0.5` balance and mono folddown ordering, `SoundRuntime` `sound balance` / `sound mono` command handling and validation, and `sound help` documentation.

## Verification (Turn 84)
- Build `2460` (`Run-AudioHud.ps1 -Action build -Num 2460`): built Release x64 targets cleanly (`Exit=0`, `12.03s`).
- Full CTest `2461` (no filter, 82 tests): `82/82` passed (`100%`, `22.19 sec`, `Exit=0`).


## Implemented (Turn 85)

### 1. Audio Disassembly Parity (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`)
- Disassembled `SDinoSound` attenuation (`0x004C009A`–`0x004C0144`), `SSound::Create3DBuffer` (`0x004C48A4`), `SSound` distance helper (`0x004C4AA9`), 3D cull check (`0x004C5A0C`), and deferred `SetMinDistance`/`SetMaxDistance` callers (`0x004C1A07`, `0x004C28C0`, `0x004C40B0`) from the original binary.
- Added exact disassembly-grounded constants: `kSoundDefaultMinDistance = 50.0f` (`0x42480000` @ `0x004C00BB`), `kSoundDefaultMaxDistance = 400.0f` (`0x43C80000` @ `0x004C00C2`), `kSoundAttenuationHalfSlope = 0.5f` (`0x005C18F0`), `kDsbcaps3DBuffer = 0x200B2u` (`0x004C48DB`, confirming `DSBCAPS_MUTE3DATMAXDISTANCE`), and `kDsbcaps2DBuffer = 0x000E2u` (`0x004C4A45`).
- Added `computeDinoSoundMillibels(distance, minDistance, maxDistance)` (exact `_ftol(10000 * (1 - 0.5 * t)) - 10000` ramp in `[min, max]`, `0` mB inside `min`, `-10000` mB beyond `max`), `shouldCull3DSoundAtDistance(distance)` (`distance >= 400.0f`), and selectable `AttenuationModel::DinoLinearMillibel` on `SpatialSoundParams` (default remains `InverseClamped` for backward compatibility).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testDinoSoundAttenuationAndCullParity()` covering the disassembled constants/flags, `computeDinoSoundMillibels()` edge/midpoint/NaN cases, `shouldCull3DSoundAtDistance()` boundary checks, and `computeSpatialGains()` with `AttenuationModel::DinoLinearMillibel`.

## Verification (Turn 85)
- Build `2462` (`Run-AudioHud.ps1 -Action build -Num 2462`): built Release x64 targets cleanly (`Exit=0`, `15.83s`).
- Full CTest `2463` (no filter, 82 tests): `82/82` passed (`100%`, `26.67 sec`, `Exit=0`).


## Implemented (Turn 86)

### 1. Runtime Attenuation Model & 3D Cull Wiring (`Native/audio/audio_mixer.hpp`, `Native/audio/audio_mixer.cpp`, `Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `attenuationModelName(AttenuationModel)` (`"inverse"` / `"dino"`).
- Added `SoundRuntime::setAttenuationModel()` / `attenuationModel()` (default `InverseClamped`) and `SoundRuntime::setCull3DAt400()` / `cull3DAt400()` (default `false`), wired into `scaleParams()`, `playCueById()`, `updateEmitters()`, and `probeClip3D()` (which now uses `kSoundDefaultMinDistance`/`kSoundDefaultMaxDistance` and `computeDinoSoundMillibels()` in `DinoLinearMillibel` mode and appends `model=`/`culled=`).
- Added `SOUND ATTEN [inverse|dino|toggle]` and `SOUND CULL3D [on|off|toggle]` console commands and documented them in `formatSoundHelp()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testDinoSoundAttenuationAndCullParity()` to cover `attenuationModelName()`, `sound atten` / `sound cull3d` console commands and validation, `sound probe` with `DinoLinearMillibel`, `playCueById()` culling at `>= 400.0f`, and `updateEmitters()` culling at `>= 400.0f`.

## Verification (Turn 86)
- Build `2466` (`Run-AudioHud.ps1 -Action build -Num 2466`): built Release x64 targets cleanly (`Exit=0`, `4.2s`).
- Full CTest `2467` (no filter, 82 tests): `82/82` passed (`100%`, `22.09 sec`, `Exit=0`).


## Implemented (Turn 87)

### 1. Uniform 3D Cull & Diagnostics (`Native/audio/sound_runtime.hpp`, `Native/audio/sound_runtime.cpp`)
- Added `SoundRuntimeStats::culledSounds` and private helper `SoundRuntime::isCulledBy400(scaled, outDistance)`.
- Extended `cull3DAt400_` gating uniformly across `playCueById()`, `playDinoCueAt()`, `playProjectileImpactAt()`, `update()` HUD event dispatch, and `updateEmitters()` (incrementing `culledSounds` when culling discrete plays or stopping a live emitter beyond `400.0f`).
- Extended `formatSoundStatus()` (`SOUND SHOW`) to report `atten=`, `cull3d=`, `cull_ev=`, `muted=`, `mono=`, `bal=`, and `lim=`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testDinoSoundAttenuationAndCullParity()` to verify `culledSounds` increments for `playCueById()`, `playDinoCueAt()`, `playProjectileImpactAt()`, and `updateEmitters()` stopping a live far emitter, and to verify the new `SOUND SHOW` diagnostic fields.

## Verification (Turn 87)
- Build `2470` (`Run-AudioHud.ps1 -Action build -Num 2470`): built Release x64 targets cleanly (`Exit=0`, `6.08s`).
- Full CTest `2471` (no filter, 82 tests): `82/82` passed (`100%`, `21.22 sec`, `Exit=0`).


## Implemented (Turn 88)

### 1. HUD Corpus Parity (`Native/hud/hud_callbox.hpp`, `Native/hud/hud_callbox.cpp`)
- Added `kCallBoxDefaultRangeMeters = 100.0f` derived from corpus `Equip.sss` (`object CallBox { set Range 100 }`).
- Replaced both `150.0f` `// PLACEHOLDER` defaults on `CallBoxTarget::lureRangeMeters` and `makeDefaultCallBoxTargets()` with `kCallBoxDefaultRangeMeters`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Updated `testHudCallBox()` to assert `kCallBoxDefaultRangeMeters == 100.0f` and default target `lureRangeMeters` parity.
- Updated `audio_hud_corpus` to verify `Equip.sss` `object CallBox` `Range` matches `pp::hud::kCallBoxDefaultRangeMeters` (`100.0f`).

## Verification (Turn 88)
- Build `2472` (`Run-AudioHud.ps1 -Action build -Num 2472`): built Release x64 targets cleanly (`Exit=0`, `9.18s`).
- Full CTest `2473` (no filter, 82 tests): `82/82` passed (`100%`, `21.39 sec`, `Exit=0`).


## Implemented (Turn 89)

### 1. Audio Buffer Diagnostics (`Native/audio/sound_runtime.cpp`)
- Wired disassembly-grounded `kDsbcaps3DBuffer` (`0x200B2u`, `SSound::Create3DBuffer` @ `0x004C48DB`) and `kDsbcaps2DBuffer` (`0x000E2u`, `SSound::Create3DBuffer` @ `0x004C4A45`) into `SoundRuntime`:
  - `formatBufferInfo()` (`SDXSoundBuffer`) now reports `caps=0x200b2` when 3D sound is enabled and `caps=0x000e2` when 3D sound is disabled.
  - `formatCreate3DBuffer()` (`SDXSound3DBuffer`) now reports `caps=0x200b2`.
  - `formatSpatialProbe()` (`SpatialProbe`) now reports `caps=0x200b2`.
- Audited remaining `// PLACEHOLDER` markers across `Native/audio/*` and `Native/hud/*` against `_local_disasm/` (`SDECrosshair::vtable[2]` confirms `setscopefov` parses an integer via `atoi` into `[this + 0xc8]`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `sound probe` reports `caps=0x200b2`, `sound 3dbuffer` reports `caps=0x200b2`, and `sound buffer` reports `caps=0x200b2` (3D enabled) vs `caps=0x000e2` (3D disabled).

## Verification (Turn 89)
- Build `2474` (`Run-AudioHud.ps1 -Action build -Num 2474`): built Release x64 targets cleanly (`Exit=0`, `6.03s`).
- Full CTest `2475` (no filter, 82 tests): `82/82` passed (`100%`, `20.58 sec`, `Exit=0`).

## Implemented (Turn 90)

### 1. Optics `setscopefov` Integer Parsing (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`, `Native/hud/hud_runtime.cpp`)
- Grounded `setscopefov` console parsing in `SDECrosshair::vtable[2]` (`0x00441204..0x0044123F`, string `0x005F1D9C`):
  - Parses argument via `std::atoi()` (matching `call dword ptr [0x5c07a8]` at `0x00441226`).
  - Added `OpticsState::setScopeFovInt(int)` and `OpticsState::scopeFovInt()` storing the raw `int32` matching `[this + 0xc8]` at `0x0044123F`, while clamping `scopeFovDeg_` to `[2.0f, baseFovDeg_]`.
  - Removed unused `parseFloat` helper from `hud_optics.cpp`.
  - Updated `HudRuntime::formatOptics()` (`hud optics`) to emit `scopeFovInt=`.
- Confirmed `cl_huddepth` (`0x005EED4C`) is present in `_local_disasm/strings_gameplay.txt` with no disassembly xrefs in `_local_disasm/disasm_gameplay.txt`; existing `HudRuntime` cvar storage (`set cl_huddepth` / `cl_huddepth` / `hud cvars` / `HudFrameOutput::hudDepth`) remains intact.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Verified `setscopefov 16` yields `scopeFovInt() == 16` and `4.0x` zoom on `64` base FOV.
- Verified `setscopefov 16.9` truncates to `scopeFovInt() == 16` via `atoi`.
- Verified `setscopefov 0.5` yields `scopeFovInt() == 0` and clamps `effectiveFovDeg()` to `2.0f`.
- Verified `hud optics` output includes `scopeFovInt=`.

## Verification (Turn 90)
- Build `2476` (`Run-AudioHud.ps1 -Action build -Num 2476`): built Release x64 targets cleanly (`Exit=0`, `5.89s`).
- Full CTest `2477` (no filter, 82 tests): `82/82` passed (`100%`, `20.59 sec`, `Exit=0`).

## Implemented (Turn 91)

### 1. Shared Equipment `vtable[6]` Readout Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `0x005C0FBC` (`f32 = 10.0f`, xref `0x0045F1DB`) in shared base-class `vtable[6]` (`0x0045F194..0x0045F1EF`, shared across `SDEBinoc`, `SDWFoam`, `SDWRail`, and 6 more classes):
  - Added `kEquipBaseReadoutScale = 10.0f` and kept `kBinocZoomStepRef` as a compatibility alias.
  - Added `computeEquipReadoutValue(bool useOverride, int overrideValue, float rawValue)` mirroring `0x0045F1AE..0x0045F1EC`: when `[this + 0x174] == 1`, returns `max(0, [this + 0x170])`; otherwise returns `_ftol(float([this + 0x138]) * 10.0f)` truncation.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `kEquipBaseReadoutScale == 10.0f`, override clamping (`<= 0` -> `0`), and `_ftol` truncation (`2.79f -> 27`, `-1.29f -> -12`, `0.0f -> 0`).

## Verification (Turn 91)
- Build `2478` (`Run-AudioHud.ps1 -Action build -Num 2478`): built Release x64 targets cleanly (`Exit=0`, `6.52s`).
- Full CTest `2479` (no filter, 82 tests): `82/82` passed (`100%`, `21.98 sec`, `Exit=0`).

## Implemented (Turn 92)

### 1. Shared Equipment `vtable[2]` & `vtable[13]` Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `[this + 0x174]` as the `solidbar` flag from shared base-class `vtable[2]` (`0x00461156..0x004612CE`, shared across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, and 5 more classes):
  - `"solidbar?"` (`0x005F3914`) returns `[this + 0x174]`.
  - `"maxammo?"` (`0x005F3908`) returns `[this + 0x16c]` when `[this + 0x174] == 1`, else `0x0A` (`10`, `kEquipContinuousMaxAmmo`).
  - `"numclips?"` (`0x005F3920`) returns `[this + 0x180]`; `"cliptype?"` (`0x005F392C`) returns `[this + 0x184]`.
  - Added `computeEquipMaxAmmo(bool solidBar, int maxAmmo)`.
  - Updated `computeEquipReadoutValue(bool solidBar, int ammoValue, float chargeValue)` parameter names to match `solidbar` semantics.
- Grounded shared base-class `vtable[13]` (`0x00461E14..0x00461EF3`, shared across `SDEBinoc`, `SDWFoam`, `SDWRail`, and 6 more classes):
  - Added `isEquipUseBlocked(bool solidBar, float timer, float cooldown, int ammoValue, float chargeValue, float cost)` returning `true` when `[this + 0x144] < [this + 0x13c]`, or when `solidbar == 1` and `[this + 0x170] <= 0`, or when `solidbar != 1` and `[this + 0x138] < [this + 0x12c]` (with non-finite guards).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `kEquipContinuousMaxAmmo == 10`, `computeEquipMaxAmmo` for both `solidbar=1` and `solidbar=0`, and `isEquipUseBlocked` cooldown/ammo/charge gating in both modes.

## Verification (Turn 92)
- Build `2480` (`Run-AudioHud.ps1 -Action build -Num 2480`): built Release x64 targets cleanly (`Exit=0`, `6.21s`).
- Full CTest `2481` (no filter, 82 tests): `82/82` passed (`100%`, `20.85 sec`, `Exit=0`).

## Implemented (Turn 93)

### 1. Shared Equipment `vtable[4]` & `vtable[19]` Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared base-class `vtable[4]` (`0x0045FF5E..0x00460115`, shared across `SDEDinoBait`, `SDEStasisMine`, `SDWFoam`, and 6 more classes):
  - Added `kEquipTimerCount = 5`, `kEquipTimerSaturated = std::numeric_limits<float>::max()` (`0x7F7FFFFF`), and `EquipTimerBank` matching the 5 consecutive timer/limit pairs at `(+0x144,+0x158)` .. `(+0x154,+0x168)`.
  - Added `tickEquipTimers(EquipTimerBank& bank, bool active, float dt)` mirroring the `[this + 0x4] == 0` early-out and per-pair `if (timer <= limit) timer += dt; else timer = FLT_MAX;` update (with non-finite guards).
- Grounded shared base-class `vtable[19]` (`0x00462A79..0x00462AC9`, shared across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, and 8 more classes):
  - Added `kEquipFlagReloading = 0x02u` (bit 1 cleared via `and ecx, 0xfffffffd` at `0x00462A90`).
  - Added `finishEquipReload(std::uint32_t& flags, int ammoValue, int maxAmmo, float& reloadTimer)` clearing `kEquipFlagReloading`, returning `true` when `ammoValue >= maxAmmo`, else resetting `reloadTimer` (`[this + 0x160]`) to `0.0f` and returning `false`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `tickEquipTimers` inactive early-out, `<= limit` advancement, and `> limit` saturation to `FLT_MAX`.
- Added assertions verifying `finishEquipReload` flag clearing, unrelated flag preservation, full-ammo return (`true`), and partial-ammo timer reset (`false`).

## Verification (Turn 93)
- Build `2482` (`Run-AudioHud.ps1 -Action build -Num 2482`): built Release x64 targets cleanly (`Exit=0`, `5.77s`).
- Full CTest `2483` (no filter, 82 tests): `82/82` passed (`100%`, `20.66 sec`, `Exit=0`).

## Implemented (Turn 94)

### 1. Deployable Equipment & Static Readout Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `SDECrosshair` / `SDEMap` `vtable[6]` (`0x0043F7E0..0x0043F7F6`): added `kCrosshairStaticReadout = 10` (`0x0A`).
- Grounded `SDEDinoBait::vtable[6]` (`0x00441EC8..0x00441EE2`) and `SDEStasisMine::vtable[6]` (`0x0044317F..0x00443199`): added `computeDeployableReadout(int remainingCount)` returning `[this + 0x16c]` directly without `solidbar` branching or clamping.
- Grounded `SDEDinoBait::vtable[13]` (`0x00441A60..0x00441AE5`) and `SDEStasisMine::vtable[13]` (`0x00442CFE..0x00442D73`) deployable consumption & empty-item feedback (contrasting with deployable `vtable[10]` returning `1` at `0x00441F20`/`0x00443DD0` vs `0` at `0x0043F800`):
  - Added `kDeployableItemUsedDialog = "screens.scr:itemuseddialog"` (`0x005F21C0`), `kDeployableItemUsedDialogMs = 5000u` (`0x1388`), and `kDinoBaitMaxCount = 3` (`0x00441AE0`).
  - Added `DeployableUseResult` and `tryConsumeDeployableItem(int& remainingCount, int initialMaxCount, bool showItemUsedOnEmpty)` returning 0-based `slotIndex = initialMaxCount - remainingCount` and decrementing remaining count, or emitting `screens.scr:itemuseddialog` for `5000` ms when empty.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `kCrosshairStaticReadout == 10`, `computeDeployableReadout` raw passthrough (including `0` and `-1`), `DinoBait` 3-slot consumption order (`0, 1, 2`) blocking at `0`, and `StasisMine` empty-item `screens.scr:itemuseddialog` / `5000 ms` feedback.

## Verification (Turn 94)
- Build `2484` (`Run-AudioHud.ps1 -Action build -Num 2484`): built Release x64 targets cleanly (`Exit=0`, `6.05s`).
- Full CTest `2485` (no filter, 82 tests): `82/82` passed (`100%`, `20.17 sec`, `Exit=0`).

## Implemented (Turn 95)

### 1. Crosshair Active-Flag & Rangefinder Throttle Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `SDECrosshair::vtable[13]` (`0x004400E9..0x00440104`): added `kCrosshairFlagActive = 0x01u` and `isCrosshairFlagActive(std::uint32_t flags)` testing bit 0 of `[this + 0x14]`.
- Grounded `SDECrosshair::vtable[14]` (`0x004413AD..0x0044151C`):
  - Added `kCrosshairRangefinderThrottleMs = 250u` (`0xFA` added to `[0x0070ECC0]` at `0x00441449`, skipping when `nowMs <= lastTickMs + 0xFA` via `jbe 0x441690`).
  - Added `kCrosshairRangefinderMaxDistance = 1024.0f` (`0x44800000` pushed at `0x004414EB`).
  - Added `kCrosshairRangefinderNoTarget = -1.0f` (`0xBF800000` written to out-distance at `0x0044143D`).
  - Added `CrosshairRangefinderThrottle` with `shouldSample(std::uint32_t nowMs)`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `isCrosshairFlagActive`, the `250 ms` / `1024.0f` / `-1.0f` constants, and `CrosshairRangefinderThrottle::shouldSample` boundary behavior (`+100 ms` skip, exact `+250 ms` skip, `+251 ms` sample, and window reset).

## Verification (Turn 95)
- Build `2486` (`Run-AudioHud.ps1 -Action build -Num 2486`): built Release x64 targets cleanly (`Exit=0`, `6.22s`).
- Full CTest `2487` (no filter, 82 tests): `82/82` passed (`100%`, `20.25 sec`, `Exit=0`).

## Implemented (Turn 96)

### 1. Crosshair Init & Vtable[5]/[7]/[9]/[11] Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `SDECrosshair::vtable[1]` (`0x0043FB67..0x0043FCCC`):
  - Added `kCrosshairModelSource = "ModelFiles"` (`0x005F1B0C`), `kCrosshairModelClass = "Weapons"` (`0x005F1B04`), `kCrosshairModelName = "Crosshair"` (`0x005F1AF8`), `kCrosshairInitialAnim = "Normal"` (`0x005F1B18`).
  - Added `kCrosshairInitModelScale = 16.0f` (`0x41800000` at `0x0043FBF2`), `kCrosshairInitDefaultAlpha = 1.0f` (`0x3F800000` at `0x0043FC9B`, `[this + 0x50]`), `kCrosshairInitInvalidHandle = -1` (`0xFFFFFFFF` at `0x0043FC37`, `[this + 0x5c]`).
  - Added `CrosshairInitState` and `initCrosshairState()` including `slotA4`/`slotA8` setters mirroring `SDECrosshair::vtable[7]` (`0x00441880..0x0044189D`) and `SDECrosshair::vtable[9]` (`0x004418A0..0x004418BD`).
- Grounded `SDECrosshair::vtable[5]` (`0x00441860`, returns `0`), `SDEDinoBait::vtable[5]` (`0x00441EE3`, returns `1`), `SDEStasisMine::vtable[5]` (`0x0044319A`, returns `1`), and shared `vtable[11]` (`0x0043F820`, returns `false`): added `computeCrosshairVtable5()`, `computeDeployableVtable5()`, and `isEquipSharedVtable11()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `initCrosshairState()` strings, scale/alpha/handle/active-flag defaults, `slotA4`/`slotA8` setters, `computeCrosshairVtable5() == 0`, `computeDeployableVtable5() == 1`, and `!isEquipSharedVtable11()`.

## Verification (Turn 96)
- Build `2488` (`Run-AudioHud.ps1 -Action build -Num 2488`): built Release x64 targets cleanly (`Exit=0`, `6.16s`).
- Full CTest `2489` (no filter, 82 tests): `82/82` passed (`100%`, `20.34 sec`, `Exit=0`).

## Implemented (Turn 97)

### 1. Shared Equipment Init & Vtable[8]/[12]/[14]/[15..18] Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared `SDEDinoBait` / `SDEStasisMine` / `SDWFoam` `vtable[1]` (`0x0045F1F0..0x0045F3B1`):
  - Added `kEquipInitZeroDwordCount = 9` (`[this + 0x28..0x48]`), `EquipBaseInitState`, and `initEquipBaseState()` matching `"ModelFiles"` (`0x005F3838`), `"Normal"` (`0x005F3844`), scale `16.0f` (`0x41800000` at `0x0045F29E`), default alpha `1.0f` (`0x3F800000` at `0x0045F37A`, `[this + 0x50]`), invalid handle `-1` (`0xFFFFFFFF` at `0x0045F2F8`, `[this + 0x5c]`), zeroed `uint16_t` pair (`[this + 0x60]`, `[this + 0x62]`), and inactive flags `0` (`[this + 0x14]`, contrasting with `SDECrosshair::vtable[1]` setting `1`).
- Grounded shared equipment vtable stubs:
  - `computeEquipSharedVtable8()` (`0x0043BF00..0x0043BF17`, returns `1.0f` from `0x005C0EE8`, `kEquipSharedVtable8Scale = 1.0f`).
  - `computeEquipSharedVtable12()` (`0x0043BF40..0x0043BF53`, returns `0`).
  - `computeEquipSharedVtable14()` (`0x00462A62..0x00462A78`, returns `1`).
  - `computeEquipSharedVtable15()`..`18()` (`0x0043BF60`, `0x0043BF80`, `0x0043BFA0`, `0x0043BFC0`, all return `0`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions verifying `initEquipBaseState()` defaults (including 9 zeroed transform dwords and `flags == 0`) and exact return values for `computeEquipSharedVtable8()`, `12()`, `14()`, and `15()`..`18()`.

## Verification (Turn 97)
- Build `2490` (`Run-AudioHud.ps1 -Action build -Num 2490`): built Release x64 targets cleanly (`Exit=0`, `5.98s`).
- Full CTest `2491` (no filter, 82 tests): `82/82` passed (`100%`, `21.61 sec`, `Exit=0`).


## Implemented (Turn 98)

### 1. Scoped Weapon Attachment Init Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `SDWRifle::vtable[1]` (`0x00464C6A..0x00464D8A`, `vt=0x005C22A8`) and `SDWTranqR::vtable[1]` (`0x0046689D..0x004669C2`, `vt=0x005C24A0`):
  - Added `kScopeAttachmentObjectBytes = 0xA4u` (164 bytes), `kScopeAttachmentModelSource = "ModelFiles"` (`0x005F4100` / `0x005F4678`), `kScopeAttachmentModelClass = "Equipment"` (`0x005F40F4` / `0x005F466C`), `kScopeAttachmentModelName = "Scope"` (`0x005F40EC` / `0x005F4664`), and `kTranqRModelOffset3C = -4.0f` (`0xC0800000` at `0x004668EA`).
  - Added `ScopeAttachmentInitResult` and `initScopedWeaponAttachment(baseInitOk, hasScope, modelFound, isTranqR)` modeling base-init early-out (`0x0045F1F0`), TranqR-only `-4.0f` offset write, `hasScope == 0` bypass, `0xA4`-byte allocation, `"ModelFiles"/"Equipment"/"Scope"` lookup, null-handle cleanup, and attachment success.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering base-init failure early-out, `SDWRifle` without `hasScope`, null `Scope` model lookup failure, and `SDWTranqR` attachment with `-4.0f` offset and `0xA4`-byte allocation.

## Verification (Turn 98)
- Build `2492` (`Run-AudioHud.ps1 -Action build -Num 2492`): built Release x64 targets cleanly (`Exit=0`, `5.85s`).
- Full CTest `2493` (no filter, 82 tests): `82/82` passed (`100%`, `21.00 sec`, `Exit=0`).


## Implemented (Turn 99)

### 1. Shrink Ray, Stasis & Railgun Disassembly Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `SDWShrink::vtable[1]` (`0x004656FA..0x0046584C`, `vt=0x005C2350`):
  - Added `kShrinkArcObjectBytes = 0xA4u`, `kShrinkArcModelSource = "ModelFiles"` (`0x005F4328`), `kShrinkArcModelClass = "Weapons"` (`0x005F4320`), `kShrinkArcModelName = "shrink_arc"` (`0x005F4314`), `kShrinkArcParentTableSlots = 2u`, and `kShrinkArcParentTableBytes = 8u`.
  - Added `ShrinkArcInitResult` and `initShrinkWeaponAttachment(baseInitOk, modelFound)`.
- Grounded `SDWShrink::vtable[4]` (`0x00465A8D..0x00465B1C`, `vt=0x005C2350`):
  - Added `kShrinkArcActiveWeaponState = 2`, `kShrinkArcVisibleFlagMask = 0x1u`, and `isShrinkArcVisible(weaponState, flags188)`.
- Grounded `SDWShrink::vtable[16]` (`0x00465E87..0x00465EE2`, `vt=0x005C2350`):
  - Added `kShrinkStopAnimActiveState = 1`, `ShrinkStopAction`, and `planShrinkWeaponStop(animState)`.
- Grounded `SDWStasis::vtable[1]` (`0x004663D6..0x00466419`, `vt=0x005C23F8`):
  - Added `StasisInitResult` and `initStasisWeapon(baseInitOk)` modeling `[[this+0x18C]+0x88] = 1` on success.
- Grounded `SDWRail::vtable[1]` (`0x00463D3B..0x00463E2A`, `vt=0x005C2254`) loop sound registration metadata:
  - Added `kRailLoopSoundCategory = "Weapon"` (`0x005F3E18`), `kRailLoopSoundName = "ws-railgun-loop"` (`0x005F3E08`), and `kRailLoopSoundOffset = 0x1A4u`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `initShrinkWeaponAttachment`, `isShrinkArcVisible`, `planShrinkWeaponStop`, `initStasisWeapon`, and `SDWRail::vtable[1]` loop sound constants.

## Verification (Turn 99)
- Build `2494` (`Run-AudioHud.ps1 -Action build -Num 2494`): built Release x64 targets cleanly (`Exit=0`, `5.91s`).
- Full CTest `2495` (no filter, 82 tests): `82/82` passed (`100%`, `21.12 sec`, `Exit=0`).


## Implemented (Turn 100)

### 1. Scoped Weapon Command Dispatch & Looping Sound Lifecycle (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared scoped weapon `vtable[2]` across `SDWRail` (`0x00463E2B`, `vt=0x005C2254`), `SDWRifle` (`0x00465025`, `vt=0x005C22A8`), and `SDWTranqR` (`0x00466C68`, `vt=0x005C24A0`):
  - Added `kScopedHasScopeOffset = 0x198u`, `kScopedZoomFovOffset = 0x19Cu`, `kScopedZoomedOffset = 0x1A0u`.
  - Added `ScopedWeaponDispatchResult` and `dispatchScopedWeaponCommand(state, command, zoomFovValue, isRailgun, railUseAllowed)` modeling `"zoomfov"`, `"zoomed"`, railgun-only `"use"` pre-check (`0x46410b`/`0x463950`), weapon state `3`/`4` zoom clear, `"loadscope"`, and `"usescope"` gating.
- Grounded looping weapon sound `vtable[17]`/`vtable[18]` lifecycle:
  - Added `kShrinkLoopSoundOffset = 0x198u`, `LoopingWeaponSoundAction`, and `planRailLoopStart()` (`0x00464086`), `planRailLoopStop()` (`0x004640C8`), `planShrinkLoopStart()` (`0x00465EE3`), and `planShrinkLoopStop()` (`0x00465F25`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `dispatchScopedWeaponCommand`, offset constants, and `planRailLoopStart`/`Stop` and `planShrinkLoopStart`/`Stop`.

## Verification (Turn 100)
- Build `2496` (`Run-AudioHud.ps1 -Action build -Num 2496`): built Release x64 targets cleanly (`Exit=0`, `6.03s`).
- Full CTest `2497` (no filter, 82 tests): `82/82` passed (`100%`, `21.43 sec`, `Exit=0`).


## Implemented (Turn 101)

### 1. Shared Equipment/Weapon Query, Use Gate & Vtable[5] Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared equipment/weapon `vtable[2]` query dispatch (`0x00461156`, shared across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +5 more):
  - Added `kEquipMaxAmmoOffset = 0x16Cu`, `kEquipCurrentAmmoOffset = 0x170u`, `kEquipSolidBarFlagOffset = 0x174u`, `kEquipNumClipsOffset = 0x180u`, `kEquipClipTypeOffset = 0x184u`, `kEquipBarModeMaxAmmo = 10`.
  - Added `EquipQueryState`, `EquipQueryResult`, and `dispatchEquipBaseQuery(state, query)` handling `"maxammo?"` (`0x005F3908`), `"solidbar?"` (`0x005F3914`), `"numclips?"` (`0x005F3920`), and `"cliptype?"` (`0x005F392C`).
- Grounded shared equipment/weapon `vtable[13]` fire/use gate (`0x00461E14`, shared across `SDEBinoc`, `SDWFoam`, `SDWRail`, +6 more):
  - Added `kEquipEnergyCostOffset = 0x12Cu`, `kEquipCurrentEnergyOffset = 0x138u`, `kEquipCooldownMinOffset = 0x13Cu`, `kEquipCooldownTimerOffset = 0x144u`, `kEquipProjectileSpecOffset = 0x18Cu`, `kEquipProjectileObjectBytes = 0x1F0u` (also used by `SDWShrink::vtable[15]` @ `0x00465B59`).
  - Added `EquipUseGateOutcome` and `evaluateEquipUseGate(solidBar, cooldownTimer, cooldownMin, currentAmmo, currentEnergy, energyCost)` matching `0x00461E54..0x00461EF2`.
- Grounded shared weapon `vtable[5]` (`0x0043F7C0`, shared across `SDWFoam`, `SDWRail`, `SDWRifle`, +5 more):
  - Added `computeWeaponSharedVtable5()` returning `1` (contrasting with `SDECrosshair::vtable[5]` returning `0` at `0x00441860`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `dispatchEquipBaseQuery`, `evaluateEquipUseGate` (solid and energy modes), `computeWeaponSharedVtable5`, and all grounded offset/size constants.

## Verification (Turn 101)
- Build `2498` (`Run-AudioHud.ps1 -Action build -Num 2498`): built Release x64 targets cleanly (`Exit=0`, `6.01s`).
- Full CTest `2499` (no filter, 82 tests): `82/82` passed (`100%`, `20.38 sec`, `Exit=0`).


## Implemented (Turn 102)

### 1. Shared Equipment Vtable[3]/[7]/[9], Crosshair Offsets & Shrink Projectile Spawn (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared equipment name getter & stub vtable slots:
  - Shared `vtable[3]` (`0x0043BE90`, across `SDEBinoc`, `SDECrosshair`, `SDEDinoBait`, +10 more): added `kEquipNameOffset = 0x7Cu` and `dispatchEquipName(name)`.
  - Shared `vtable[7]` (`0x0043BEE0`) / `vtable[9]` (`0x0043BF20`, across `SDEBinoc`, `SDEDinoBait`, `SDEMap`, +9 more) no-op stubs: added `isEquipSharedVtable7NoOp()` / `isEquipSharedVtable9NoOp()`.
  - `SDECrosshair::vtable[12]` (`0x00441840`, `vt=0x005C1B30`) no-op stub: added `isCrosshairVtable12NoOp()`.
- Grounded `SDECrosshair::vtable[2]` (`0x00441116`, `vt=0x005C1B30`) field offsets: `kCrosshairScopeActiveOffset = 0xB0u`, `kCrosshairBinocActiveOffset = 0xB4u`, `kCrosshairScopeFovIntOffset = 0xC8u`.
- Grounded `SDWShrink::vtable[15]` (`0x00465B1F`, `vt=0x005C2350`) projectile spawn plan: added `kEquipOwnerOffset = 0x84u`, `kProjectileOwnerOffset = 0x1B4u`, `kProjectileSpecModelNameOffset = 0x10u`, `kProjectileSpecModelClassOffset = 0x14u`, `kShrinkProjectileModelSource = "ModelFiles"` (`0x005F4374`), `ShrinkProjectileSpawnPlan`, and `planShrinkProjectileSpawn(...)`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `dispatchEquipName`, `isEquipSharedVtable7NoOp`/`isEquipSharedVtable9NoOp`, `isCrosshairVtable12NoOp`, `SDECrosshair::vtable[2]` field offsets, and `planShrinkProjectileSpawn` (alloc fail and `0x1F0` success paths).

## Verification (Turn 102)
- Build `2501` (`Run-AudioHud.ps1 -Action build -Num 2501`): built Release x64 targets cleanly (`Exit=0`, `6.41s`).
- Full CTest `2502` (no filter, 82 tests): `82/82` passed (`100%`, `21.39 sec`, `Exit=0`).


## Implemented (Turn 103)

### 1. Shared Equipment Vtable[12/14/15/16/17/18] Stubs & `SRailTrail::vtable[24]` (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared equipment constant-return virtual stubs:
  - `dispatchEquipSharedVtable12()` (`0x0043BF40`, returns `0`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +8 more).
  - `dispatchEquipSharedVtable14()` (`0x00462A62`, returns `1`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +8 more).
  - `dispatchEquipSharedVtable15()` (`0x0043BF60`, returns `0`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +7 more).
  - `dispatchEquipSharedVtable16()` (`0x0043BF80`, returns `0`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +7 more).
  - `dispatchEquipSharedVtable17()` (`0x0043BFA0`, returns `0`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +6 more).
  - `dispatchEquipSharedVtable18()` (`0x0043BFC0`, returns `0`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +6 more).
- Grounded `SRailTrail::vtable[24]` (`0x00464520..0x0046460E`, `vt=0x005C21C8`):
  - Added `kRailTrailFrameMs = 100u` (`0x64`), `kRailTrailMaxFrames = 11u` (`0x0B`), `kRailTrailStartMsOffset = 0x1ACu`, `kRailTrailLastFrameOffset = 0x1B0u`, `kRailTrailTableOffset = 0x1B4u`, `kRailTrailTextureName = "rail_trail"` (`0x005F3FE8`).
  - Added `RailTrailTickPlan` and `planRailTrailTick(nowMs, startMs, lastFrame)`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `dispatchEquipSharedVtable12/14/15/16/17/18` and `planRailTrailTick` (unchanged frame no-op, frame advance, final frame `10`, and removal at `step >= 11`).

## Verification (Turn 103)
- Build `2503` (`Run-AudioHud.ps1 -Action build -Num 2503`): built Release x64 targets cleanly (`Exit=0`, `6.13s`).
- Full CTest `2504` (no filter, 82 tests): `82/82` passed (`100%`, `20.48 sec`, `Exit=0`).


## Implemented (Turn 104)

### 1. Shared Equipment Vtable[6]/[19] & `SDWShrink::vtable[16]` (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded shared equipment `vtable[6]` ammo/charge readout (`0x0045F194`, across `SDEBinoc`, `SDWFoam`, `SDWRail`, +6 more):
  - Added `kEquipChargeReadoutScale = 10.0f` (`0x005C0FBC`) and `dispatchEquipAmmoReadout(solidBar, currentAmmo, currentEnergy)`.
  - Discrete/solid mode (`[this + 0x174] == 1`) returns `max(0, [this + 0x170])`; bar/energy mode returns `trunc([this + 0x138] * 10.0f)` (`_ftol` at `0x59B058`).
- Grounded shared equipment `vtable[19]` (`0x00462A79`, across `SDEBinoc`, `SDEDinoBait`, `SDEStasisMine`, +8 more):
  - Added `kEquipStateTimerOffset = 0x160u`, `kEquipFlagsOffset = 0x188u`, `kEquipFlagBit1 = 0x2u`, `EquipVtable19Result`, and `dispatchEquipSharedVtable19(flags, currentAmmo, maxAmmo)`.
  - Clears bit 1 (`0xFFFFFFFD`) in `[this + 0x188]`; returns `1` if `currentAmmo >= maxAmmo`, otherwise clears `[this + 0x160] = 0` and returns `0`.
- Grounded `SDWShrink::vtable[16]` (`0x00465E87`, `vt=0x005C2350`):
  - Added `kShrinkSoundHandleOffset = 0xF8u`, `kShrinkAnimObjectOffset = 0x04u`, `ShrinkVtable16Plan`, and `planShrinkVtable16(animState)`.
  - Stops loop sound handle `[this + 0xF8]`, stops anim object `[this + 0x04]` when `animState == 1`, and returns `dispatchEquipSharedVtable16()` (`0`).

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `dispatchEquipAmmoReadout`, `dispatchEquipSharedVtable19`, and `planShrinkVtable16`.

## Verification (Turn 104)
- Build `2505` (`Run-AudioHud.ps1 -Action build -Num 2505`): built Release x64 targets cleanly (`Exit=0`, `5.99s`).
- Full CTest `2506` (no filter, 82 tests): `82/82` passed (`100%`, `20.50 sec`, `Exit=0`).


## Implemented (Turn 105)

### 1. Deployable Equipment `vtable[13]` Spawn/Deploy Parity (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- Grounded `SDEDinoBait::vtable[13]` (`0x00441A17..0x00441BA1`, `vt=0x005C1B94`):
  - Added `kDinoBaitObjectBytes = 0x1F8u`, `kDinoBaitSlotsOffset = 0x194u`, `kDeployForwardDistance = 5.0f` (`0x40A00000` at `0x00441B1B`), `kDinoBaitThrowParam = 2.0f` (`0x40000000` at `0x00441B95`), `kDinoBaitEntityName = "SDEDinoBait"` (`0x005F1E4C`), `DinoBaitDeployPlan`, and `planDinoBaitDeploy(remainingCount)`.
- Grounded `SDEStasisMine::vtable[13]` (`0x00442CC4..0x00442E69`, `vt=0x005C1C78`):
  - Added `kStasisMineObjectBytes = 0x200u`, `kStasisMineHandleOffset = 0x194u`, `kStasisMineConfigSrcOffset = 0x19Cu`, `kStasisMineOwnerDstOffset = 0x194u`, `kStasisMineConfigDstOffset = 0x1ECu`, `kStasisMineStateDstOffset = 0x1F0u`, `StasisMineDeployPlan`, and `planStasisMineDeploy(remainingCount)`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `planDinoBaitDeploy` (empty block, slot 0 `+0x194`, slot 2 `+0x19C`, `0x1F8` alloc, `5.0f` forward offset, `2.0f` throw param, `"SDEDinoBait"`) and `planStasisMineDeploy` (count 0 `"screens.scr:itemuseddialog"` for `5000 ms`, count decrement, `0x200` alloc, owner/config copy, state clear).

## Verification (Turn 105)
- Build `2507` (`Run-AudioHud.ps1 -Action build -Num 2507`): built Release x64 targets cleanly (`Exit=0`, `6.19s`).
- Full CTest `2508` (no filter, 82 tests): `82/82` passed (`100%`, `20.58 sec`, `Exit=0`).


## Implemented (Turn 106)

### 1. Screen Layout Slots & `SPlayer::vtable[26]` Collision Toast Parity (`Native/hud/hud_screens.hpp`, `Native/hud/hud_screens.cpp`)
- Added 3 missing `screens.scr` slots grounded in `_local_disasm/disasm_gameplay.txt`:
  - `ScreenLayoutSlot::PrizeDialog`: `"gameinfo screens.scr:prizedialog"` (`0x005F5EA0`, `MapBehaviors::TrophyRoomMapBehavior::vtable[3]` `0x00479A31..0x00479A8C`).
  - `ScreenLayoutSlot::ItemUsedDialog`: `"screens.scr:itemuseddialog"` (`0x005F21C0`, `SDEStasisMine::vtable[13]` `0x00442D12`, `5000 ms`).
  - `ScreenLayoutSlot::OutOfBounds`: `"screens.scr:outofbounds"` (`0x005FB3A0`, `SPlayer::vtable[26]` `0x004B6BD5`, `5000 ms`).
- Added `kHudToastDefaultDurationMs = 5000u` (`0x1388`, shared by `0x00442D0D` and `0x004B6BD0` calling `0x473694`).
- Grounded `SPlayer::vtable[26]` (`0x004B6AED..0x004B6C39`, `vt=0x005C43A0`) collision bitmask priority and out-of-bounds HUD toast guard:
  - `kPlayerCollisionStaticActor = 0x0010u`, `kPlayerCollisionTreePixel = 0x0002u`, `kPlayerCollisionTree = 0x0001u`, `kPlayerCollisionTerrain = 0x0100u`, `kPlayerCollisionWater = 0x0400u`, `kPlayerCollisionOtherActor = 0x0020u`, `kPlayerCollisionOutOfBoundsOffset = 0x8Du`.
  - Added `PlayerCollisionToastPlan` and `planPlayerCollisionToast(collisionFlags, terrainOutOfBounds, outOfBoundsActive)`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added assertions covering `PrizeDialog`, `ItemUsedDialog`, `OutOfBounds` formatting/lookup and `planPlayerCollisionToast` priority order, `5000 ms` duration, and active-toast suppression.

## Verification (Turn 106)
- Build `2509` (`Run-AudioHud.ps1 -Action build -Num 2509`): built Release x64 targets cleanly (`Exit=0`, `12.18s`).
- Full CTest `2510` (no filter, 82 tests): `82/82` passed (`100%`, `24.66 sec`, `Exit=0`).

## Implemented (Turn 107)

### 1. `SPlayer` Damage / Hurt / Death Reaction & Sound Slot Parity (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- Grounded `SPlayer` (`vt=0x005C43A0`) combat/audio reaction methods in `_local_disasm/disasm_gameplay.txt`:
  - `SPlayer::vtable[35]` (`0x004B687E`): `isPlayerDeadState(state)` (`[this+0x250]` in `{7, 8, 9}`).
  - `SPlayer::vtable[36]` (`0x004B68D0`): `isPlayerHurtState(state, hasActiveEquipment)` (`[this+0x250]` in `{4, 5, 6}` and active equipment).
  - `SPlayer::vtable[27]` (`0x004B5FE6`): `evaluatePlayerProjectileDamage(...)` with `kPlayerDamageDivisor = 2000.0f` (`0x005C1FC4`), `kPlayerStunDamageType = 3` (`0x004B6070`) halving damage and setting `kPlayerStunTimerSec = 30.0f` (`0x41F00000` at `0x004B6093`), invulnerability early-out, and lethal death trigger guard.
  - `SPlayer::vtable[37]` (`0x004B669C`): `planPlayerHurtReaction(...)` with thresholds `kPlayerHurtThresholdHigh = 0.5f` (`0x005C18F0`) and `kPlayerHurtThresholdLow = 0.25f` (`0x005C4470`), hurt flash parameters `(1.125f, 1.0f, 0.0f, 0.0f, 0.8f)` (`0x004B6754..0x004B6762`), already-hurt suppression, and `rand() % 3` pain slots `{11, 12, 13}` (`player-pain01..03`).
  - `SPlayer::vtable[40]` (`0x004B6173`): `planPlayerDeathReaction(...)` selecting states `7`/`8`/`9`, clearing active timer (`[this+0x27c] = 0`), and ordering bone crunch (`10`, `"bone crunch"` `0x005FAE10`) before death (`9`) for `attackerKind == 1`.
  - Added `playerSoundSlotCueId(PlayerSoundSlot)` and `dispatchPlayerSoundSlots(...)` for live playback through `IAudioBackend` / `AudioCueTable`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testPlayerDamageHurtDeathParity()` covering `isPlayerDeadState`, `isPlayerHurtState`, `evaluatePlayerProjectileDamage`, `planPlayerHurtReaction`, `planPlayerDeathReaction`, and ordered `dispatchPlayerSoundSlots` playback through `SoftwareAudioMixer`.

## Verification (Turn 107)
- Build `2512` (`Run-AudioHud.ps1 -Action build -Num 2512`): built Release x64 targets cleanly (`Exit=0`, `3.85s`).
- Full CTest `2513` (no filter, 82 tests): `82/82` passed (`100%`, `22.38 sec`, `Exit=0`).

## Implemented (Turn 108)

### 1. `SPlayer::vtable[38]/[39]` Posture Transitions (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- Added `PlayerPostureResult` and `planPlayerPostureTransition(currentState, requestedState)`:
  - Grounded in `_local_disasm/disasm_gameplay.txt` (`SPlayer::vtable[38]` `0x004B67EE`, `SPlayer::vtable[39]` `0x004B6836`, `vt=0x005C43A0`).
  - Allows `Stand` (`1`) and `Crouch` (`2`) transitions when alive; ignores requests when `isPlayerDeadState(currentState)` (`{7, 8, 9}`) or when `requestedState` is not a posture state.

### 2. `AudioHudSession` Player Combat/Audio/Toast Integration (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `AudioHudPlayerHitResult` and `AudioHudSession::applyPlayerProjectileHit(...)` composing `SPlayer::vtable[27]`/`[37]`/`[40]`:
  - Invulnerable early-out, `kPlayerStunDamageType` (`3`) halving + `30.0f` stun timer, hurt flash (`1.125f` s) + already-hurt suppression, `AreaLimitations::soundPct` and `AudioBus::Sfx` scaling.
  - Lethal hits clear stun/hurt timers, stop active callbox and weapon loops, and dispatch ordered `BoneCrunch` (`10`) -> `Death` (`9`) slots through `dispatchPlayerSoundSlots(...)`.
- Added `AudioHudSession::requestPlayerPosture(...)` and `AudioHudSession::applyPlayerCollisionToast(...)` (wiring `pp::hud::planPlayerCollisionToast` for `SPlayer::vtable[26]` `0x004B6AED`).
- Ticks `playerHurtFlashRemainingSec_` and `playerStunTimerSec_` down in `step()`, clears all player reaction state in `reset()`, and reports `dmgHits=`, `toasts=`, and `pstate=` in `formatStats()`.

### 3. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testPlayerPostureAndSessionReactions()` covering `planPlayerPostureTransition`, `applyPlayerProjectileHit` (invulnerable, stun/flash/pain, repeat hurt suppression, timer decay, lethal maul hit loop stop + cue ordering), dead posture guard, out-of-bounds collision toast routing, `formatStats()`, and `reset()`.

## Verification (Turn 108)
- Build `2514` (`Run-AudioHud.ps1 -Action build -Num 2514`): built Release x64 targets cleanly (`Exit=0`, `7.34s`).
- Full CTest `2515` (no filter, 82 tests): `82/82` passed (`100%`, `20.33 sec`, `Exit=0`).

## Implemented (Turn 109)

### 1. `SPlayer` Message Dispatch, Attachment Pose & Equip Frame Parity (`Native/audio/hud_audio_bridge.hpp`, `Native/audio/hud_audio_bridge.cpp`)
- Grounded additional `SPlayer` (`vt=0x005C43A0`) helpers directly in `_local_disasm/disasm_gameplay.txt`:
  - `SPlayer::vtable[8]` (`0x004B0A8F..0x004B0B2A`): `PlayerMessageRoute` and `routePlayerMessage(currentState, msgKind, handlerHandled)` — dead guard via `vtable[35]`, `msgKind == 1` -> primary (`0x004B3D51`), `msgKind == 3` -> tertiary (`0x004B5123`), else/unhandled -> base (`0x0040EBD0`).
  - `SPlayer::vtable[11]` (`0x004B5223..0x004B5342`) & `vtable[12]` (`0x004B5345..0x004B5469`): `kPlayerRadToDeg = 57.29577951308232` (`qword ptr [0x5c4458]`), `PlayerAttachmentPose`, and `computePlayerAttachmentPose(...)` adding offset with `y += height * scale` and converting radians to degrees.
  - `SPlayer::vtable[34]` (`0x004B546C..0x004B556F`): `PlayerEquipFrameStep` and `stepPlayerEquipAnimationFrame(activeEquipIndex, loopEnabled, currentFrame, frameCount)` — active equipment index `< 0` guard, `[equip+8]` bit 0 loop gate, and frame wrap at `frameCount`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testPlayerMessageAttachmentAndEquipFrame()` covering dead/alive message routing, attachment position & radian-to-degree rotation math, and equipment frame stepping/wrapping/bounds guards.

## Verification (Turn 109)
- Build `2516` failed to compile `audio_hud_tests.cpp` (missing `using namespace pp::audio;` in the new test function); fixed and rebuilt.
- Build `2518` (`Run-AudioHud.ps1 -Action build -Num 2518`): built Release x64 targets cleanly (`Exit=0`, `4s`).
- Full CTest `2519` (no filter, 82 tests): `82/82` passed (`100%`, `21.57 sec`, `Exit=0`).

## Implemented (Turn 110)

### 1. Wire `SPlayer` Message Routing, Attachment Pose & Equip Frame into `AudioHudSession` (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `AudioHudSession::routePlayerMessage(msgKind, handlerHandled)` delegating to `pp::audio::routePlayerMessage(static_cast<int>(playerAnimState_), ...)` (`SPlayer::vtable[8]`, `0x004B0A8F`) and incrementing `stats_.playerMessagesRouted` when not `IgnoredDead`.
- Added `AudioHudSession::updatePlayerAttachmentPose(...)` delegating to `computePlayerAttachmentPose(...)` (`SPlayer::vtable[11]/[12]`, `0x004B5223`/`0x004B5345`) and caching `lastAttachmentPose_`.
- Added `AudioHudSession::stepPlayerEquipAnimation(activeEquipIndex, loopEnabled, frameCount)` delegating to `stepPlayerEquipAnimationFrame(...)` (`SPlayer::vtable[34]`, `0x004B546C`), advancing `playerEquipFrame_`, and incrementing `stats_.equipFrameSteps` on valid steps.
- Exposed `lastAttachmentPose()` and `playerEquipFrame()`, appended `msgs=` and `eqSteps=` to `formatStats()`, and cleared all new state/counters in `reset()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testPlayerMessageAttachmentAndEquipFrame()` to verify `AudioHudSession` message routing (alive + dead block), cached attachment pose, inactive/advance/wrap equipment frame steps, `formatStats()`, and `reset()`.

## Verification (Turn 110)
- Build `2520` (`Run-AudioHud.ps1 -Action build -Num 2520`): built Release x64 targets cleanly (`Exit=0`, `4.54s`).
- Full CTest `2521` (no filter, 82 tests): `82/82` passed (`100%`, `20.33 sec`, `Exit=0`).

## Implemented (Turn 111)

### 1. Ground `Reclaimer` Deployable Reclaim Callbacks (`Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`)
- `Reclaimer::vtable[2]` (`0x004B75A0..0x004B7668`, `vt=0x005C447C`):
  - Added `kReclaimerPlayerOffset = 0x04u`, `kPlayerDinoBaitOffset = 0x268u`, `kDinoBaitSlotCount = 3u`, `DinoBaitReclaimState`, `ReclaimResult`, and `reclaimDinoBait(state, targetHandle)`.
  - Increments `[item + 0x16C]` unconditionally, searches deployed slots `[item + 0x194]`, `[item + 0x198]`, `[item + 0x19C]` for `targetHandle` and clears the first matching slot to `0`, and returns `1`.
- `Reclaimer::vtable[4]` (`0x004B7670..0x004B76C3`, `vt=0x005C447C`):
  - Added `kPlayerStasisMineOffset = 0x26Cu`, `StasisMineReclaimState`, and `reclaimStasisMine(state)`.
  - Increments `[item + 0x16C]` unconditionally, clears `[item + 0x194]` to `0`, and returns `1`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended deployable tests to verify `reclaimDinoBait()` (slot 1 `+0x198`, slot 2 `+0x19C`, and unmatched handle still incrementing count and returning `1`) and `reclaimStasisMine()` (incrementing count, clearing `+0x194`, returning `1`).

## Verification (Turn 111)
- Build `2530` (`Run-AudioHud.ps1 -Action build -Num 2530`): built Release x64 targets cleanly (`Exit=0`, `6.19s`).
- Full CTest `2531` (no filter, 82 tests): `82/82` passed (`100%`, `21.41 sec`, `Exit=0`).

## Implemented (Turn 112)

### 1. Wire Stateful Deployables & Reclaim Callbacks into `AudioHudSession` (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Embedded `pp::hud::DinoBaitReclaimState` (initialized to `kDinoBaitMaxCount = 3`) and `pp::hud::StasisMineReclaimState` (initialized to `1`) in `AudioHudSession`.
- Added `deployDinoBait(handle)`, `deployStasisMine(handle, areaLimitations)`, `reclaimDinoBait(targetHandle)`, `reclaimStasisMine()`, and `resetDeployables(baitCount, mineCount)`.
- `deployStasisMine()` plays `kWeaponCueStasisMine` (`ws-stasis-mine`) scaled by SFX bus and `AreaLimitations::soundPct` when allowed, and records `screens.scr:itemuseddialog` (`5000 ms`) when empty.
- Added `deployablesDeployed`, `deployablesReclaimed`, `itemUsedDialogsShown` to `AudioHudSessionStats`, appended `deployed=`, `reclaimed=`, `itemUsed=` to `formatStats()`, and reset deployable state in `reset()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testSessionDeployablesAndReclaim()` covering initial counts, deploying 3 baits into slots `0..2`, rejecting the 4th bait, reclaiming matching & unmatched bait handles, deploying a stasis mine with audio cue playback, empty-mine `itemuseddialog`, reclaiming the stasis mine, `formatStats()`, and `reset()`.

## Verification (Turn 112)
- Build `2534` (`Run-AudioHud.ps1 -Action build -Num 2534`): built Release x64 targets cleanly (`Exit=0`, `3.9s`).
- Full CTest `2535` (no filter, 82 tests): `82/82` passed (`100%`, `20.40 sec`, `Exit=0`).

## Implemented (Turn 113)

### 1. Deployable Lifecycle in `AudioHudSession` (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added death-gating to `deployDinoBait()` and `deployStasisMine()` using `isPlayerDeadState(static_cast<int>(playerAnimState_))` so dead players cannot deploy items, emit cues, or open `itemuseddialog`.
- Decayed `lastItemUsedDialogMs_` across `AudioHudSession::step(dtSec)`, clearing `lastItemUsedDialogKey_` once expired.
- Added armed stasis mine periodic beep cue (`kWeaponCueMineBeep` / `"ws-mine-beep"`, VA `0x005F21A8`) ticked in `step()` with `kStasisMineBeepIntervalSec = 1.0f` (`// PLACEHOLDER: pending original binary parity`), reset on deploy/reclaim/detonate/reset.
- Added `detonateStasisMine(position, areaLimitations)` which clears the armed handle and beep timer and plays `kWeaponCueMineExplosion` (`ws-mine-explosion`) scaled by SFX bus and `AreaLimitations::soundPct`.
- Added `stasisMineBeeps` and `stasisMineDetonations` to `AudioHudSessionStats`, appended `mineBeeps=` and `mineDet=` to `formatStats()`, and added `stasisMineBeepTimerSec()`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Added `testSessionDeployableLifecycle()` covering periodic `ws-mine-beep` emission across `step()`, `itemuseddialog` timer decay and clear, one-shot `detonateStasisMine()` (`ws-mine-explosion`), `formatStats()`, death-gating for bait and stasis mine deploys, and `reset()`.

## Verification (Turn 113)
- Build `2539` (`Run-AudioHud.ps1 -Action build -Num 2539`): built Release x64 targets cleanly (`Exit=0`, `3.76s`).
- Full CTest `2540` (no filter, 82 tests): `82/82` passed (`100%`, `20.62 sec`, `Exit=0`).

## Implemented (Turn 114)

### 1. Spatialized Stasis Mine Cues & SFX Gain Consolidation (`Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`)
- Added `stasisMinePosition_` and `stasisMinePosition()` to `AudioHudSession`, plus optional `const Vec3* deployPosition = nullptr` on `deployStasisMine()` (defaulting to `sound_.listener().position`).
- Emitted both `kWeaponCueStasisMine` (`ws-stasis-mine`) on deploy and periodic `kWeaponCueMineBeep` (`"ws-mine-beep"`, VA `0x005F21A8`) in `step()` from `stasisMinePosition_` so distance attenuation and stereo pan respond to mine placement.
- Cleared `stasisMinePosition_` on `reclaimStasisMine()`, `detonateStasisMine()`, and `resetDeployables()`.
- Consolidated the repeated `AreaLimitations::soundPct` + `AudioBus::Sfx` clamping logic into a local `computeSfxAreaGain()` helper used across `step()`, `applyPlayerProjectileHit()`, `deployStasisMine()`, and `detonateStasisMine()`.
- Gated `EquipmentUseKind::StasisMine` cue forwarding in `step()` on `!isPlayerDeadState(static_cast<int>(playerAnimState_))` in addition to `snapshot.vitals.health > 0.0f`.

### 2. Tests (`Native/tests/audio_hud_tests.cpp`)
- Updated `testSessionDeployableLifecycle()` to deploy a stasis mine at an explicit 3D position (`{12, 0, 0}`), verify distance attenuation and positive stereo pan on both the deploy cue and periodic `ws-mine-beep`, and verify `detonateStasisMine()` clears `stasisMinePosition()`.

## Verification (Turn 114)
- Build `2541` (`Run-AudioHud.ps1 -Action build -Num 2541`): built Release x64 targets cleanly (`Exit=0`, `4.67s`).
- Full CTest `2542` (no filter, 82 tests): `82/82` passed (`100%`, `20.49 sec`, `Exit=0`).

## Implemented (Turn 115)
- `Native/audio/audio_hud_session.cpp`:
  - Extended `AudioHudSession::step()` death-gating to use `!playerAlive` (`snapshot.vitals.health <= 0.0f || isPlayerDeadState(playerAnimState_)`) instead of `snapshot.vitals.health <= 0.0f` alone: stops `callBoxLoop` and `weaponLoop`, and filters `callBoxAudioEvents` to `CallBoxAudioEventKind::LoopStop` only even if a caller passes stale `health > 0` after `applyPlayerProjectileHit()` kills the player.
  - Added deployable state fields (`bait=`, `mines=`, `mineArmed=`) to `AudioHudSession::formatStatus()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to verify `formatStatus()` deployable fields (`bait=`, `mines=`, `mineArmed=0`/`1`) and dead-state gating of mine beeps, active weapon loop, and non-`LoopStop` callbox events when `step()` receives stale `snapshot.vitals.health > 0`.

## Verification (Turn 115)
- Build `2545` (`Run-AudioHud.ps1 -Action build -Num 2545`): built Release x64 targets cleanly (`Exit=0`, `3.85s`).
- Full CTest `2546` (no filter, 82 tests): `82/82` passed (`100%`, `20.56 sec`, `Exit=0`).

## Implemented (Turn 116)
- `Native/audio/sound_runtime.hpp`:
  - Added `SoundRuntime::resetHudDispatcher()` to reset `hudDispatcher_` edge-detection state cleanly when a lethal hit is processed outside `SoundRuntime::update()`.
- `Native/audio/audio_hud_session.cpp`:
  - In `AudioHudSession::step()`, when `isPlayerDeadState(playerAnimState_)` is true (even if the caller passes stale `snapshot.vitals.health > 0`), pass a synthesized `health = 0.0f` snapshot and empty `HudAudioTriggers{}` to `sound_.update()` so edge triggers (e.g. `mineBeep`, `mineExplosion`, weapon/footstep cues) are suppressed and loops are not briefly restarted before the post-update stop.
  - Also suppress `audioTriggers` in `sound_.update()` when `snapshot.vitals.health <= 0.0f`.
  - In `AudioHudSession::applyPlayerProjectileHit()`, call `sound_.resetHudDispatcher()` when a lethal hit transitions to a dead state so the subsequent `step()` with `health = 0.0f` does not emit a duplicate `player-death` cue.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to pass active `HudAudioTriggers` (`mineBeep`, `mineExplosion`) during the dead-state stale-health `step()` and verify `deadStep.soundEvents.empty()`.

## Verification (Turn 116)
- Build `2547` (`Run-AudioHud.ps1 -Action build -Num 2547`): built Release x64 targets cleanly (`Exit=0`, `4.79s`).
- CTest `2548`: failed `audio_hud_synthetic` (`81/82`) — caught duplicate `player-death` edge inside `HudAudioDispatcher::diff()` when `deadSnapshot.vitals.health` dropped `100 -> 0`.
- Build `2549` (`Run-AudioHud.ps1 -Action build -Num 2549`): rebuilt cleanly after adding `SoundRuntime::resetHudDispatcher()` (`Exit=0`, `7.12s`).
- Full CTest `2550` (no filter, 82 tests): `82/82` passed (`100%`, `21.03 sec`, `Exit=0`).

## Implemented (Turn 117)
- `Native/audio/audio_hud_session.cpp`:
  - In `AudioHudSession::step()`, synthesize `deadSnapshot` (`vitals.health = 0.0f`) once before calling both `hud_.update()` and `sound_.update()` when `isPlayerDeadState(playerAnimState_)` is true and the caller passes a stale `snapshot.vitals.health > 0`. This ensures `HudRuntime` unequips the callbox, drops queued `equipmentUseEvents`, and renders dead vitals consistently with `SoundRuntime`.
  - Clear `lastItemUsedDialogMs_` / `lastItemUsedDialogKey_` on lethal hits in `AudioHudSession::applyPlayerProjectileHit()` and when `!playerAlive` in `AudioHudSession::step()` so an active `itemuseddialog` never persists after death.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to verify lethal hit clears an active `itemuseddialog`, and stale-health dead `step()` drops queued `usestasismine` (`equipmentUseEvents.empty()`), unequips `callBox_` (`!isEquipped()`), and produces empty `soundEvents` and `callBoxSoundEvents`.

## Verification (Turn 117)
- Build `2551` (`Run-AudioHud.ps1 -Action build -Num 2551`): built Release x64 targets cleanly (`Exit=0`, `4.73s`).
- CTest `2552`: `81/82` (`audio_hud_synthetic` caught `callBox_.unequip()` emitting `LoopStop` alongside queued `LoopStart`/`Roar` in raw `hudFrame.callBoxAudioEvents` because `HudRuntime` now correctly sees `health = 0.0f`).
- Build `2553` (`Run-AudioHud.ps1 -Action build -Num 2553`): rebuilt cleanly (`Exit=0`, `3.93s`).
- CTest `2554`: `81/82` (`audio_hud_synthetic` still asserted raw `hudFrame.callBoxAudioEvents` only contained `LoopStop`).
- Build `2555`: failed compile (`CuePlayResult` has no `cueName` member).
- Build `2556` (`Run-AudioHud.ps1 -Action build -Num 2556`): rebuilt cleanly checking `!isEquipped()` and `deadStep.callBoxSoundEvents.empty()` (`Exit=0`, `4.03s`).
- Full CTest `2557` (no filter, 82 tests): `82/82` passed (`100%`, `22.57 sec`, `Exit=0`).

## Implemented (Turn 118)
- `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`:
  - Exposed `hurtFlashRemainingSec`, `stunTimerSec`, `itemUsedDialogKey`, and `itemUsedDialogMs` directly on `AudioHudStepResult` and populated them at the end of `AudioHudSession::step()` so callers get a single complete frame snapshot without polling four separate getters.
  - Gated `AudioHudSession::reclaimDinoBait()` and `AudioHudSession::reclaimStasisMine()` on `isPlayerDeadState(playerAnimState_)` (returning `ReclaimResult{0, -1, 0u, remainingCount}` without mutating state or incrementing `stats_.deployablesReclaimed`), matching `deployDinoBait()` / `deployStasisMine()`. Left `detonateStasisMine()` ungated so an already-armed mine can still detonate in the world after player death.
  - Added live timer fields (`stun=`, `flash=`, `itemUsedMs=`) to `AudioHudSession::formatStatus()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to verify `AudioHudStepResult` dialog decay/expiry/death-clear fields, `formatStatus()` timer fields, dead-state reclaim gating for both bait and stasis mine, and post-death detonation of an already-armed stasis mine.

## Verification (Turn 118)
- Build `2560` (`Run-AudioHud.ps1 -Action build -Num 2560`): built Release x64 targets cleanly (`Exit=0`, `4.61s`).
- Full CTest `2561` (no filter, 82 tests): `82/82` passed (`100%`, `20.49 sec`, `Exit=0`).

## Implemented (Turn 119)
- `Native/audio/audio_hud_session.cpp`:
  - In `AudioHudSession::step()`, cleared `playerHurtFlashRemainingSec_` and `playerStunTimerSec_` alongside `lastItemUsedDialogMs_` / `lastItemUsedDialogKey_` whenever `!playerAlive` so external death (`snapshot.vitals.health <= 0.0f`) clears the same transient timers as lethal hits in `applyPlayerProjectileHit()`.
  - Gated `AudioHudSession::stepPlayerEquipAnimation()` on `isPlayerDeadState(playerAnimState_)`, returning `PlayerEquipFrameStep{false, playerEquipFrame_, false}` without mutating `playerEquipFrame_` or incrementing `stats_.equipFrameSteps`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to verify `stepPlayerEquipAnimation()` is gated when dead and that external death (`snapshot.vitals.health = 0.0f` while `playerAnimState_` is alive) clears `hurtFlashRemainingSec`, `stunTimerSec`, and `itemUsedDialogMs` / `itemUsedDialogKey` on both `AudioHudStepResult` and session getters.

## Verification (Turn 119)
- Build `2562` (`Run-AudioHud.ps1 -Action build -Num 2562`): built Release x64 targets cleanly (`Exit=0`, `4.53s`).
- CTest `2563`: `81/82` (`audio_hud_synthetic` failed new test assertion due to `damageType = 1` instead of `kPlayerStunDamageType`).
- Build `2564` (`Run-AudioHud.ps1 -Action build -Num 2564`): rebuilt Release x64 targets cleanly after using `kPlayerStunDamageType` (`Exit=0`, `3.81s`).
- Full CTest `2565` (no filter, 82 tests): `82/82` passed (`100%`, `20.31 sec`, `Exit=0`).

## Implemented (Turn 120)
- `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`:
  - Added `double itemUsedDialogAccumMs_` so sub-millisecond `dtSec` ticks accumulate accurately instead of truncating `static_cast<std::uint32_t>(dtSec * 1000.0)` to zero and stalling `lastItemUsedDialogMs_`. Cleared the accumulator whenever the dialog is set, expires, clears on death, or resets.
  - Exposed `bool playerAlive` on `AudioHudStepResult` so callers receive the unified dead-state evaluation directly from `step()`.
  - Reset `playerHurtFlash_ = PlayerHurtFlashParams{}` alongside `playerHurtFlashRemainingSec_ = 0.0f` on both lethal hits in `applyPlayerProjectileHit()` and external death in `step()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to verify sub-millisecond `itemUsedDialog` decay (5 × `0.0004s` = `2 ms`), `AudioHudStepResult::playerAlive` across alive/dead/external-death steps, and reset `playerHurtFlash_` params on death.

## Verification (Turn 120)
- Build `2566` (`Run-AudioHud.ps1 -Action build -Num 2566`): built Release x64 targets cleanly (`Exit=0`, `4.73s`).
- CTest `2567`: `81/82` (`audio_hud_synthetic` failed 2 new assertions expecting `durationOrScale == 0.0f` instead of default `kPlayerHurtFlashDuration`).
- Build `2568` (`Run-AudioHud.ps1 -Action build -Num 2568`): rebuilt Release x64 targets cleanly (`Exit=0`, `3.92s`).
- Full CTest `2569` (no filter, 82 tests): `82/82` passed (`100%`, `20.57 sec`, `Exit=0`).

## Implemented (Turn 121)
- `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`:
  - Added `bool isPlayerDead() const noexcept` (`SPlayer::vtable[35]`, `0x004B687E`) and `bool isPlayerHurt(bool hasActiveEquipment = true) const noexcept` (`SPlayer::vtable[36]`, `0x004B68D0`) accessors delegating to `isPlayerDeadState()` / `isPlayerHurtState()`, and reused `isPlayerDead()` across `step()`, `stepPlayerEquipAnimation()`, `deployDinoBait()`, `deployStasisMine()`, `reclaimDinoBait()`, and `reclaimStasisMine()`.
  - Reset `playerHurtFlash_ = PlayerHurtFlashParams{}` when `playerHurtFlashRemainingSec_` naturally decays to `0.0f` in `step()`, matching the death reset path so stale flash params are not retained after expiry.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to verify `isPlayerDead()` / `isPlayerHurt(bool)` transitions across non-lethal hurt hits and lethal death, as well as natural expiry resetting `playerHurtFlash_` to default `PlayerHurtFlashParams{}`.

## Verification (Turn 121)
- Build `2570` (`Run-AudioHud.ps1 -Action build -Num 2570`): built Release x64 targets cleanly (`Exit=0`, `4.77s`).
- Full CTest `2571` (no filter, 82 tests): `82/82` passed (`100%`, `20.94 sec`, `Exit=0`).

## Implemented (Turn 122)
- `Native/audio/audio_hud_session.cpp`:
  - Included `dead=` and `hurt=` flags in `AudioHudSession::formatStatus()` using `isPlayerDead()` (`SPlayer::vtable[35]`, `0x004B687E`) and `isPlayerHurt()` (`SPlayer::vtable[36]`, `0x004B68D0`).
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` to assert `formatStatus()` outputs `dead=1 hurt=0`, `dead=0 hurt=1`, and `dead=0 hurt=0` across dead, non-lethal hurt, and reset states.

## Verification (Turn 122)
- Build `2572` (`Run-AudioHud.ps1 -Action build -Num 2572`): built Release x64 targets cleanly (`Exit=0`, `4.66s`).
- Full CTest `2573` (no filter, 82 tests): `82/82` passed (`100%`, `20.84 sec`, `Exit=0`).

## Implemented (Turn 123)
- `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`:
  - Added pure helpers `computePlayerHurtFlashAlpha()` and `buildPlayerHurtFlashOverlay()` grounded in `SPlayer::vtable[37]` (`0x004B669C`, `kPlayerHurtFlashDuration = 1.125f` at `0x004B6762`, `RGBA = {1, 0, 0, 0.8}` at `0x004B6754..0x004B675D`) converting active hurt-flash timer state into normalized alpha `[0..flash.alpha]` and a full-screen `HudSpriteCommand` (`id="player_hurt_flash"`, `layer=50`, `AlphaBlend`).
  - Added `hurtFlashAlpha`, `hasHurtFlashOverlay`, and `hurtFlashOverlay` fields to `AudioHudStepResult` and populated them in `AudioHudSession::step()` using `hud_.config().viewportWidth` / `viewportHeight`.
  - Added `isPlayerHurtFlashActive()` and `playerHurtFlashAlpha()` accessors on `AudioHudSession` and reported `flashAlpha=` in `AudioHudSession::formatStatus()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testSessionDeployableLifecycle()` with unit tests for `computePlayerHurtFlashAlpha()` clamping/decay, `buildPlayerHurtFlashOverlay()` RGBA tint/dimensions (full, half, inactive), `AudioHudStepResult` hurt-flash overlay population/expiry/death clearing, and `formatStatus()` `flashAlpha=` output.

## Verification (Turn 123)
- Build `2574` (`Run-AudioHud.ps1 -Action build -Num 2574`): built Release x64 targets cleanly (`Exit=0`, `4.82s`).
- Full CTest `2575` (no filter, 82 tests): `82/82` passed (`100%`, `20.85 sec`, `Exit=0`). (Note: initial `2575` attempt took over a stale lock from `pp-audio-hud`, which was cleanly released before re-running `2575`.)

## Implemented (Turn 124)
- `Native/audio/hud_audio_bridge.cpp`:
  - Fixed `planPlayerHurtReaction()` hurt-tier threshold comparisons from `>=` to strict `>` matching `SPlayer::vtable[37]` (`0x004B66EC..0x004B6729`): `fcomp qword ptr [0x5c18f0]` (`0.5`) / `[0x5c4470]` (`0.25`) followed by `fnstsw ax; test ah, 0x41; jne`, so `<= 0.5` (and NaN) skips `HurtHigh` (4) and `<= 0.25` (and NaN) skips `HurtMid` (5) into `HurtLow` (6).
- `Native/tests/audio_hud_tests.cpp`:
  - Updated `SPlayer::vtable[37]` boundary assertions to verify `0.51f -> HurtHigh`, `0.5f -> HurtMid`, `0.26f -> HurtMid`, `0.25f -> HurtLow`, `0.24f -> HurtLow`, and `NaN -> HurtLow`.

## Verification (Turn 124)
- Build `2576` (`Run-AudioHud.ps1 -Action build -Num 2576`): built Release x64 targets cleanly (`Exit=0`, `4.54s`).
- Full CTest `2577` (no filter, 82 tests): `82/82` passed (`100%`, `20.76 sec`, `Exit=0`).

## Implemented (Turn 125)
- `Native/audio/hud_audio_bridge.cpp`:
  - Fixed `evaluatePlayerProjectileDamage()` death-trigger comparison from `newHealth <= 0.0f` to `!(newHealth > 0.0f)` matching `SPlayer::vtable[27]` (`0x004B60BA..0x004B60C5`): `fcomp dword ptr [0x5c0f10]` (`0.0f`) followed by `fnstsw ax; test ah, 0x41; je`, so both `<= 0.0f` and `NaN` trigger death when not already dead.
- `Native/tests/audio_hud_tests.cpp`:
  - Added exact `0.0f` and `NaN` death-trigger assertions for `evaluatePlayerProjectileDamage()`.

## Verification (Turn 125)
- Build `2578` (`Run-AudioHud.ps1 -Action build -Num 2578`): built Release x64 targets cleanly (`Exit=0`, `4.51s`).
- Full CTest `2579` (no filter, 82 tests): `82/82` passed (`100%`, `21.05 sec`, `Exit=0`).

## Implemented (Turn 126)
- `Native/audio/audio_mixer.cpp`:
  - Made `linearToMillibels()` NaN-safe (`if (!(gain > 0.0f)) return kMinMillibels;`), avoiding `std::lround(NaN)` UB and returning the `-10000` mB silent floor for non-positive or NaN gains.
- `Native/hud/hud_layout.cpp`:
  - Made `CrosshairTargetProbe::recordResult()` NaN-safe (`if (!(rawDistance >= 0.0f && rawDistance <= kCrosshairTargetRaycastRange))`), ensuring NaN distances map to `kCrosshairTargetNoHitDistance` (`-1.0f`) instead of poisoning `lastDistance`.
- `Native/tests/audio_hud_tests.cpp`:
  - Added NaN assertions for `linearToMillibels()` and `CrosshairTargetProbe::recordResult()`.

## Verification (Turn 126)
- Build `2580` (`Run-AudioHud.ps1 -Action build -Num 2580`): built Release x64 targets cleanly (`Exit=0`, `6.17s`).
- Full CTest `2581` (no filter, 82 tests): `82/82` passed (`100%`, `20.68 sec`, `Exit=0`).

## Implemented (Turn 127)
- `Native/audio/audio_hud_session.cpp`:
  - Made `computeSfxAreaGain()`, `floatToByte()`, and `computePlayerHurtFlashAlpha()` NaN-safe so NaN inputs clamp to `0` instead of poisoning gains or triggering `std::lround(NaN)` UB.
- `Native/audio/audio_mixer.cpp`:
  - Made `clampf()` NaN-safe (`if (!(v > lo)) return lo;`) and guarded `SoftwareAudioMixer::mixInt16()` so NaN samples output silence (`0`) rather than full-scale `-32767` or `std::lround(NaN)` UB.
- `Native/audio/weather_audio.cpp`:
  - Made `computeWeatherLoopMillibels()` NaN-safe (`if (!(elementCount > 0.0f)) return std::clamp(elem.loopMinVolumeMb, kMinMillibels, kMaxMillibels);`).
- `Native/audio/sound_runtime.cpp`:
  - Removed redundant `std::lround()` around integer-returning `linearToMillibels(gains.attenuation)` in the spatial probe report.
- `Native/hud/hud_layout.cpp`:
  - Made `clampf()` NaN-safe and guarded `hud_time` `missionTimeSeconds` with `std::isfinite(...) && > 0.0f` capped at `359999.0f` before `static_cast<int>`.
- `Native/hud/hud_screens.cpp`:
  - Guarded `formatElapsedMmSs()` with `std::isfinite(seconds) && seconds > 0.0f` capped at `359999.0f` before `std::floor` + `static_cast<int>`.
- `Native/tests/audio_hud_tests.cpp`:
  - Added NaN assertions for `computeHudLayout()` (`missionTimeSeconds` and `reloadProgress`), `computeWeatherLoopMillibels()`, and `computePlayerHurtFlashAlpha()`.

## Verification (Turn 127)
- Build `2583` (`Run-AudioHud.ps1 -Action build -Num 2583`): built Release x64 targets cleanly (`Exit=0`, `3.9s`).
- Full CTest `2584` (no filter, 82 tests): `82/82` passed (`100%`, `21.10 sec`, `Exit=0`).

## Implemented (Turn 128)
- `Native/hud/hud_layout.cpp`:
  - Guarded `normalizeAngleDeg()` with `if (!std::isfinite(deg)) return 0.0f;` so non-finite angles no longer propagate `NaN` into `windDirectionCardinal()` (avoiding `static_cast<std::size_t>(NaN)` UB), bearing helpers, radar/compass UV offsets, or target telemetry.
- `Native/hud/hud_optics.cpp`:
  - Guarded `OpticsState::setTargetTelemetry()` with `std::isfinite(distanceMeters)` so non-finite distances clamp to `0.0f` instead of poisoning `targetDistanceMeters_`.
- `Native/audio/weather_audio.cpp`:
  - Made `WeatherAudioController::startLoop()` and `applyLoopGainScale()` NaN-safe on `gainScale` (`(gainScale > 0.0f) ? (gainScale >= 1.0f ? 1.0f : gainScale) : 0.0f`) so `NaN` maps to `0.0f`.
- `Native/audio/wasapi_backend.cpp`:
  - Guarded `floatToPcm16()` with `if (!std::isfinite(s)) return 0;` (and included `<cmath>`) to prevent `static_cast<std::int16_t>(NaN)` UB.
- `Native/audio/sound_runtime.cpp`:
  - Guarded `registerMapEmitter()` `baseGain` with `std::isfinite(baseGain)` and rejected non-finite gain tokens in the console `play` command handler.
- `Native/tests/audio_hud_tests.cpp`:
  - Added regression assertions for `normalizeAngleDeg(NaN/Inf)`, `windDirectionCardinal(NaN)`, `WeatherAudioController::applyLoopGainScale(NaN)`, and `OpticsState::setTargetTelemetry(..., NaN, NaN)`.

## Verification (Turn 128)
- Build `2585` (`Run-AudioHud.ps1 -Action build -Num 2585`): built Release x64 targets cleanly (`Exit=0`, `10.4s`).
- Full CTest `2586` (no filter, 82 tests): `81/82` passed (`audio_hud_synthetic` failed because the new NaN telemetry check mutated the shared `optics` fixture before `applyToSnapshot`).
- Fixed the test to use a local `OpticsState nanOptics;` instance.
- Build `2587` (`Run-AudioHud.ps1 -Action build -Num 2587`): built Release x64 targets cleanly (`Exit=0`, `3.92s`).
- Full CTest `2588` (no filter, 82 tests): `82/82` passed (`100%`, `20.58 sec`, `Exit=0`).

## Implemented (Turn 129)
- `Native/audio/audio_mixer.cpp`:
  - Guarded `computeDinoSoundMillibels()` against non-finite `minDistance` and `maxDistance` (returning `kMinMillibels`) so `(distance - minDistance) / (maxDistance - minDistance)` cannot produce `NaN`/`Inf` before `static_cast<std::int32_t>`.
  - Guarded `computeSpatialGains()` against non-finite `dist` (returning zeroed `distance`, `attenuation`, `pan`, `leftGain`, and `rightGain`) instead of leaving `attenuation = 1.0f` on non-finite listener/source positions.
- `Native/hud/hud_optics.cpp`:
  - Guarded `dispatchEquipAmmoReadout()` with `if (!std::isfinite(currentEnergy)) return 0;` (matching `computeEquipReadoutValue()`) to avoid UB on `static_cast<int>(currentEnergy * kEquipChargeReadoutScale)`.
- `Native/tests/audio_hud_tests.cpp`:
  - Added regression assertions for `computeDinoSoundMillibels` with `NaN`/`Inf` bounds, `computeSpatialGains` with `NaN` listener position, and `dispatchEquipAmmoReadout` with `NaN`/`Inf` energy.

## Verification (Turn 129)
- Build `2591` (`Run-AudioHud.ps1 -Action build -Num 2591`): failed to compile `audio_hud_tests.cpp` due to missing `pp::audio::` qualification on the new assertions.
- Build `2592` (`Run-AudioHud.ps1 -Action build -Num 2592`): built Release x64 targets cleanly (`Exit=0`, `3.9s`).
- Full CTest `2593` (no filter, 82 tests): `82/82` passed (`100%`, `20.91 sec`, `Exit=0`).

## Implemented (Turn 130)
- `Native/audio/audio_bus.cpp`:
  - Guarded `AudioBusController::setDuckRampTimes()` and `AudioBusController::updateDuck()` against non-finite inputs (`std::isfinite`).
- `Native/audio/sound_scene.cpp`:
  - Made `clamp01()` NaN-safe (`if (!(v > 0.0f)) return 0.0f;`) so `applyAreaSoundLimitation(params, NaN)` silences `baseGain` instead of propagating `NaN`.
  - Guarded `ScheduledSoundQueue::schedule()` and `ScheduledSoundQueue::tick()` against non-finite `delaySec`/`dtSec`.
- `Native/audio/weather_audio.cpp`:
  - Guarded `fieldAsInt()` against non-finite and out-of-range doubles (using `std::round` and exact `[-2^63, 2^63)` bounds instead of UB-prone `std::llround`).
  - Tightened `fieldAsInt()` string-to-int fallback to trim input, check `errno == 0`, and require full-string consumption (`end == copy.c_str() + copy.size()`), preventing overflow strings like `"1e400"` from partially parsing as `1`.
- `Native/audio/audio_hud_session.cpp`:
  - Guarded `AudioHudSession::step()` timer update block with `std::isfinite(dtSec) && dtSec > 0.0`.
- `Native/tests/audio_hud_tests.cpp`:
  - Added regression assertions for `parseWeatherAudioConfig` ignoring `"1e400"` / `"-1e400"` / `1e30` fields, `applyAreaSoundLimitation(base, NaN)`, `AudioBusController::updateDuck(NaN/Inf)`, and `setDuckRampTimes(NaN, Inf)`.

## Verification (Turn 130)
- Build `2594` (`Run-AudioHud.ps1 -Action build -Num 2594`): failed on `const` `pp::sss::Document::objects()` in the new test.
- Build `2595` (`Run-AudioHud.ps1 -Action build -Num 2595`): built Release x64 targets cleanly (`Exit=0`, `3.84s`).
- Full CTest `2596` (no filter, 82 tests): `81/82` passed (`audio_hud_synthetic` failed on `WeatherElementBad` syntax).
- Build `2597` (`Run-AudioHud.ps1 -Action build -Num 2597`): built Release x64 targets cleanly (`Exit=0`, `3.95s`).
- Full CTest `2598` (no filter, 82 tests): `81/82` passed (caught `"1e400"` partially parsing as `1` in `weather_audio.cpp` `fieldAsInt()`).
- Build `2599` (`Run-AudioHud.ps1 -Action build -Num 2599`): built Release x64 targets cleanly (`Exit=0`, `1.89s`).
- Full CTest `2600` (no filter, 82 tests): `82/82` passed (`100%`, `20.52 sec`, `Exit=0`).

## Implemented (Turn 131)
- `Native/audio/script_audio.cpp`:
  - Hardened `fieldAsFloat()` to check `std::isfinite` on `double` values and, for string values, trim ASCII whitespace, clear/check `errno == 0`, require full-string consumption (`end == copy.c_str() + copy.size()`), and reject non-finite floats.
- `Native/audio/weather_audio.cpp`:
  - Hardened `parseThunderValue()` to clear/check `errno == 0`, require full-string consumption, and reject non-finite precipitation bounds (`minVal`, `maxVal`).
- `Native/audio/sound_runtime.cpp`:
  - Hardened `parseDoubleToken()` and `parseFloatToken()` to reject non-finite values (`std::isfinite`), protecting all console/emitter numeric parsing in `SoundRuntime`.
  - Guarded `ambientGainScale()` and `sfxGainScale()` against non-finite `areaLimits_.soundPct`, failing closed to `0.0f` instead of propagating `NaN` through `std::clamp`.
- `Native/hud/hud_runtime.cpp`:
  - Hardened `parseFloatToken()` to clear/check `errno == 0`, require full-string consumption, and reject non-finite values (`std::isfinite`).
- `Native/tests/audio_hud_tests.cpp`:
  - Added regression assertions for `parseWeatherAudioConfig` rejecting non-finite thunder bounds (`1e40`, `nan`), `parseDinoAudio` ignoring `"1e40"`, `SoundRuntime` rejecting `sound master 1e300` / `sound master nan`, `SoundRuntime::playCueById` silencing voices on `NaN` `AreaLimitations::soundPct`, and `HudRuntime` rejecting `set cl_fov nan` / `set cl_fov 1e40`.

## Verification (Turn 131)
- Build `2601` (`Run-AudioHud.ps1 -Action build -Num 2601`): failed on test helper method names (`setAreaLimitations` / private `ambientGainScale`).
- Build `2602` (`Run-AudioHud.ps1 -Action build -Num 2602`): failed on `SoftwareAudioMixer::initialize` and `CuePlayResult::voice` in the new test.
- Build `2603` (`Run-AudioHud.ps1 -Action build -Num 2603`): built Release x64 targets cleanly (`Exit=0`, `3.87s`).
- Full CTest `2604` (no filter, 82 tests): `82/82` passed (`100%`, `21.09 sec`, `Exit=0`).

## Implemented (Turn 132)
- `Native/audio/audio_bus.cpp`:
  - Changed `clamp01()` from `std::isnan(v)` to `!std::isfinite(v)` so `+inf`/`-inf` fail closed to `0.0f` consistently with `SoundRuntime`.
  - Replaced `std::stof` in `parseFloatToken()` with `std::strtof` + leading-whitespace guard, `errno == 0`, full-string consumption, and `std::isfinite(v)`.
- `Native/audio/audio_mixer.cpp`:
  - Guarded `SoftwareAudioMixer::mixFloat()` against non-finite stereo samples (`!std::isfinite(l)` / `!std::isfinite(r)`) before mono downmix/balance/limiter so `NaN` cannot turn into `-1.0f` DC via `clampf` and `±inf` cannot leak into `meter_`.
  - Changed `SoftwareAudioMixer::mixInt16()` sample guard from `std::isnan(tmp[i])` to `!std::isfinite(tmp[i])`.
- `Native/audio/sound_runtime.cpp`:
  - Replaced `std::stod` in `parseDoubleToken()` with `std::strtod` + ASCII whitespace trim, `errno == 0`, full-string consumption, and `std::isfinite(parsed)`.
  - Added `parseIntToken()` using `std::strtol` + ASCII whitespace trim, `errno == 0`, full-string consumption, and `[INT_MIN, INT_MAX]` range check; used it for `sound error <code>` and `set snd_3dresolution <val>` instead of `std::stoi`.
- `Native/tests/audio_hud_tests.cpp`:
  - Added `testNonFiniteAndParseHardening()` covering `AudioBusController` (`+inf`/`-inf`/`NaN` failing closed to `0.0f`, rejecting non-finite/overflow float tokens), `SoftwareAudioMixer::mixFloat`/`mixInt16` handling of `+inf`/`NaN` `baseGain`, and `SoundRuntime::executeConsoleCommand` rejecting overflowing integer codes and non-finite/overflowing gain tokens while accepting valid commands.

## Verification (Turn 132)
- Build `2605`–`2607`: failed on test call mismatches (`executeCommand`, `PcmClip`, 3-arg `mixer.play`); production files compiled cleanly.
- Build `2608` (`Run-AudioHud.ps1 -Action build -Num 2608`): built Release x64 targets cleanly (`Exit=0`, `3.96s`).
- Full CTest `2609` (no filter, 82 tests): `82/82` passed (`100%`, `21.39 sec`, `Exit=0`).

## Implemented (Turn 133)
- `Native/hud/hud_font.cpp`:
  - Added `safeNonNegative()` and `isFiniteRect()` helpers.
  - Hardened `BitmapFontAtlas::resolveGlyph()` to clamp non-finite/negative `width`, `height`, `advanceX`, and non-finite `bearingY` to `0.0f` for both explicit glyphs and fallback metrics.
  - Hardened `BitmapFontAtlas::lineHeight()` to sanitize `fallback_.lineSpacing`.
  - Guarded `BitmapFontAtlas::layoutTextBox()` against non-finite bounds so `NaN`/`±inf` rectangles mark `truncated = !text.empty()` and emit no text commands instead of bypassing clip checks.
- `Native/hud/hud_screens.cpp`:
  - Guarded `wrapHudText()` against non-finite `maxWidthPixels` so `NaN` returns the unwrapped text cleanly instead of splitting every word onto its own line.
  - Hardened `buildGameInfoPanel()` to fail closed to `1.0f` for non-finite viewport dimensions, sanitize non-finite/non-positive `content.font.lineSpacing` to `16.0f` (preventing infinite loops or `NaN` Y coordinates), and sanitize non-finite/negative `content.trophyWeightKg` to `0.0f`.
- `Native/hud/hud_runtime.cpp`:
  - Added leading ASCII whitespace rejection to `parseFloatToken()` before calling `std::strtof`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit tests covering `BitmapFontAtlas::resolveGlyph` / `lineHeight` / `measureTextWidth` / `layoutTextBox`, `wrapHudText` with `NaN` `maxWidthPixels`, and `buildGameInfoPanel` with non-finite viewport, font metrics, `elapsedSeconds`, and `trophyWeightKg`.

## Verification (Turn 133)
- Build `2610` (`Run-AudioHud.ps1 -Action build -Num 2610`): built Release x64 targets cleanly (`Exit=0`, `6.3s`).
- Full CTest `2611` (no filter, 82 tests): `82/82` passed (`100%`, `20.33 sec`, `Exit=0`).

## Implemented (Turn 134)
- `Native/audio/audio_hud_session.cpp`:
  - Hardened `computePlayerHurtFlashAlpha()` to reject non-finite `remainingSec`, `durationOrScale`, and `alpha` (preventing `inf / inf` `NaN` or `+inf` alpha clamp bypasses).
  - Hardened `buildPlayerHurtFlashOverlay()` to sanitize non-finite `viewportWidth` / `viewportHeight` to `0.0f`.
- `Native/hud/hud_layout.cpp`:
  - Hardened `projectRadarBlip()` to sanitize non-finite distance, `radarRange`, normalized distance, and `compassFovDeg` so all projected blip fields (`distance`, `worldBearingDeg`, `relativeBearingDeg`, `radarX`, `radarY`, `compassStripU`) stay finite.
  - Guarded `computeRadarDiscLayout()` against non-finite `disc.diameter`.
- `Native/hud/hud_callbox.cpp`:
  - Guarded `CallBoxState::buildLayout()` against non-finite `callDurationSec_`, `elapsedCallSec_`, and `elapsedCallSec_ / callDurationSec_` before clamping `progress`.
- `Native/hud/hud_optics.cpp`:
  - Guarded `OpticsState::buildOverlayLayout()` against non-finite `viewportW` and `viewportH`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `computePlayerHurtFlashAlpha`, `buildPlayerHurtFlashOverlay`, `projectRadarBlip`, `computeRadarDiscLayout`, and `OpticsState::buildOverlayLayout` on non-finite inputs.

## Verification (Turn 134)
- Build `2612` (`Run-AudioHud.ps1 -Action build -Num 2612`): built Release x64 targets cleanly (`Exit=0`, `7.06s`).
- Full CTest `2613` (no filter, 82 tests): `82/82` passed (`100%`, `20.69 sec`, `Exit=0`).

## Implemented (Turn 135)
- `Native/audio/audio_bus.cpp`:
  - Guarded `AudioBusController::updateDuck()` against non-finite `delta` (e.g., `0.0f * +inf` when `duckLevel_ == 1.0f` and `dtSec` overflows `float` to `+inf`).
- `Native/audio/sound_scene.cpp`:
  - Hardened `applyAreaSoundLimitation()` to sanitize non-finite `params.baseGain` to `0.0f` and clamp negative gains to `0.0f` before applying the area sound scale.
- `Native/audio/weather_audio.cpp`:
  - Clamped `elem.loopMinVolumeMb` to `[kMinMillibels, kMaxMillibels]` before computing the interpolated weather loop millibels in `computeWeatherLoopMillibels()`.
  - Guarded `WeatherAudioController::updateElementCount()` to ignore non-finite `gainScale` values (`+inf`) instead of overwriting `currentGainScale_`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `AudioBusController::updateDuck(1e300)`, `applyAreaSoundLimitation` with `NaN`/`+inf` `baseGain`, `computeWeatherLoopMillibels` with extreme `loopMinVolumeMb`, and `WeatherAudioController::updateElementCount` with `+inf` `gainScale`.

## Verification (Turn 135)
- Build `2615` (`Run-AudioHud.ps1 -Action build -Num 2615`): built Release x64 targets cleanly (`Exit=0`, `3.93s`). (Build `2614` failed to compile due to block-scoped test locals and getter name `currentGainScale()`; fixed in `2615`.)
- Full CTest `2616` (no filter, 82 tests): `82/82` passed (`100%`, `21.46 sec`, `Exit=0`).

## Implemented (Turn 136)
- `Native/audio/audio_hud_session.cpp`:
  - Guarded `AudioHudSession::step()` stasis mine beep timer against non-finite `dtSec` and `float`-overflowing finite `dtSec` (e.g., `1e300`).
- `Native/audio/hud_audio_bridge.cpp`:
  - Sanitized non-finite `viewerX`, `viewerZ`, `eyeHeight`, and `viewerYawDeg` in `computeListenerFromHud()`.
  - Clamped non-finite `gainScale`/`gain` to `0.0f` in `dispatchCallBoxEvents()`, `WeaponLoopController::update()`, `WeaponLoopController::updateGain()`, and `dispatchPlayerSoundSlots()`, and guarded `ev.lureRangeMeters` against non-finite values.
  - Widened `currentFrame + 1` to `long long` in `stepPlayerEquipAnimationFrame()` to eliminate signed integer overflow UB at `INT_MAX`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `computeListenerFromHud`, `stepPlayerEquipAnimationFrame(INT_MAX)`, `WeaponLoopController::update`/`updateGain`, `dispatchCallBoxEvents`, `dispatchPlayerSoundSlots`, and `AudioHudSession::step` mine beep timer.

## Verification (Turn 136)
- Build `2622` (`Run-AudioHud.ps1 -Action build -Num 2622`): built Release x64 targets cleanly (`Exit=0`, `3.92s`). (Builds `2620`–`2621` failed due to test-only variable names, `int16_t` PCM initializer, `AudioHudSession` ctor arg, and `SpatialGainResult` field names; fixed in `2622`.)
- Full CTest `2623` (no filter, 82 tests): `82/82` passed (`100%`, `21.30 sec`, `Exit=0`).

## Implemented (Turn 137)
- `Native/hud/hud_layout.cpp`:
  - Hardened `computeReticleLayout()` against non-finite `viewportW`, `viewportH`, and `spreadPixels`.
  - Updated `projectRadarBlip()` to sanitize non-finite deltas and use `std::hypot(dx, dz)` so large finite coordinates (e.g., `1e20f`) do not overflow `dx * dx + dz * dz`.
  - Sanitized `centerX`, `centerY`, and `blipSize` in `computeRadarDiscLayout()`, `scale`/`glyphWidth`/`advanceX` in `BitmapFontMetrics::measureTextWidth()`, geometry args in `layoutNumericDigits()`, viewport/margin in `computeHudScreenAnchors()`, and `displayScale` in `HudSpriteCatalog::deriveDigitFontMetrics()`.
  - Hardened `computeHudLayout()` against non-finite `viewportWidth`, `viewportHeight`, `crosshairBarValue`, `vitals.maxHealth`/`maxStamina`/`windSpeedMps`, and `binocTarget.distanceMeters`/`zoomFactor`.
- `Native/audio/script_audio.cpp`:
  - Clamped negative `DeathDropSoundDelay` to `0.0f` in `applyDinoFields()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `computeReticleLayout`, `projectRadarBlip` (`1e20f` hypot), `computeRadarDiscLayout`, `BitmapFontMetrics::measureTextWidth`, `layoutNumericDigits`, `computeHudScreenAnchors`, `computeHudLayout`, `HudSpriteCatalog::deriveDigitFontMetrics`, and negative `DeathDropSoundDelay` in `parseDinoAudio`.

## Verification (Turn 137)
- Build `2633` (`Run-AudioHud.ps1 -Action build -Num 2633`): built Release x64 targets cleanly (`Exit=0`, `3.82s`). (Build `2630` failed due to test-only variable/parse typos; fixed in `2631`. Run `2632` hit `0xc0000409` in the new test due to INI syntax passed to `pp::sss::parse`; fixed to SSS syntax in `2633`.)
- Full CTest `2634` (no filter, 82 tests): `82/82` passed (`100%`, `20.97 sec`, `Exit=0`).

## Implemented (Turn 138)
- `Native/audio/sound_runtime.cpp`:
  - Hardened `SoundRuntime::updateEmitters()` to require `std::isfinite(dtSec)` before advancing emitter cooldowns so `+inf`/`NaN` cannot zero out cooldowns.
  - Hardened `SoundRuntime::addEmitter()` and `SoundRuntime::registerMapSoundEmitter()` to sanitize non-finite `position`, `minDistance`, `maxDistance`, `rolloffFactor`, `baseGain`, and `intervalSec`, and to guarantee `maxDistance >= minDistance` when `minDistance > 120.0f`.
  - Clamped `seconds` in the `sound seek` console command to `>= 0.0` so logged `pos=` output matches `SoftwareAudioMixer::setVoicePositionSec`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `addEmitter` non-finite sanitization, `registerMapSoundEmitter` inverted range handling (`200.0f`/`100.0f`), `update()` with `+inf`/`NaN` `dtSec`, and `sound seek all -5` reporting `pos=0.00s`.

## Verification (Turn 138)
- Build `2641` (`Run-AudioHud.ps1 -Action build -Num 2641`): built Release x64 targets cleanly (`Exit=0`, `3.97s`). (Build `2640` failed due to test-only `SoundRuntime` ctor arg and `qNaN` variable typo; fixed in `2641`.)
- Full CTest `2642` (no filter, 82 tests): `82/82` passed (`100%`, `20.90 sec`, `Exit=0`).

## Implemented (Turn 139)
- `Native/audio/sound_runtime.cpp`:
  - Fixed `sound fade` console command to pass `clampedGain` (`[0.0, 2.0]`) instead of raw `targetGain` to `fadeAllVoices()`, `fadeStem()`, and `fadeVoiceGain()`, matching the logged `target=` value and `sound rate`/`sound gain`.
- `Native/audio/weather_audio.cpp`:
  - Clamped `minElements` and `maxElements` in `applyElementFields()` to `[0, INT32_MAX]` instead of raw `static_cast<std::int32_t>(*v)` to prevent negative values or 64-to-32-bit truncation overflow from malformed SSS scripts.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `sound fade all -5 0` / `sound fade all 10 0` clamping live voice gain to `0.0`/`2.0`, and `parseWeatherAudioConfig()` clamping `MinElements = -50` and `MaxElements = 999999999999` to `[0, INT32_MAX]`.

## Verification (Turn 139)
- Build `2648` (`Run-AudioHud.ps1 -Action build -Num 2648`): built Release x64 targets cleanly (`Exit=0`, `3.92s`). (Build `2643` fixed `pp::sss::parse` call; `2645` fixed `activeVoiceSnapshots().size()` check to query `mixer.voiceGain(emitVoice)`; `2647` fixed SSS block syntax.)
- Full CTest `2649` (no filter, 82 tests): `82/82` passed (`100%`, `20.62 sec`, `Exit=0`).

## Implemented (Turn 140)
- `Native/hud/hud_optics.cpp`:
  - Hardened `parseInt()` against signed integer overflow UB using `long long` accumulation and pre-multiply bounds checking against `INT_MIN` / `INT_MAX`.
  - Clamped scaled float-to-int conversions in `computeEquipReadoutValue()` and `dispatchEquipAmmoReadout()` to `[INT_MIN, INT_MAX]` via `double` before casting to `int`.
- `Native/audio/sound_runtime.cpp`:
  - Added `parseUnsignedToken()` helper rejecting leading signs, non-digits, and values exceeding the target maximum.
  - Updated `sound format <rate> <channels> <bits>` to use `parseUnsignedToken()` with `UINT32_MAX` / `UINT16_MAX` bounds so negative rates wrap-around and 16-bit channel/bit truncations are rejected.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks for `sound format` rejecting `-44100 2 16`, `44100 65536 16`, and `44100 2 70000` (while accepting `44100 2 16`), and `computeEquipReadoutValue` / `dispatchEquipAmmoReadout` clamping `+-1e20f` to `INT_MAX`/`INT_MIN`.

## Verification (Turn 140)
- Build `2650` (`Run-AudioHud.ps1 -Action build -Num 2650`): built Release x64 targets cleanly (`Exit=0`, `6.56s`).
- Full CTest `2651` (no filter, 82 tests): `82/82` passed (`100%`, `20.04 sec`, `Exit=0`).

## Implemented (Turn 141)
- `Native/audio/sound_runtime.cpp`:
  - Replaced all 11 remaining `std::stoull` voice-ID parsing sites (`parseHandleAndStop`, `pause`, `rate`, `gain`, `fade`, `loop`, `pos`, `3d`, `range`, `seek`, `info`) with `parseUnsignedToken(..., std::numeric_limits<VoiceHandle>::max(), parsed)` so leading signs, non-digits, and `uint64` overflows are rejected uniformly without throwing exceptions.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks verifying `sound stop` rejects `-1`, `+1`, and `99999999999999999999` with `kMsgStopNotFoundPrefix`, and `sound pause` / `sound info` reject overflowing numeric voice IDs.

## Verification (Turn 141)
- Build `2654` (`Run-AudioHud.ps1 -Action build -Num 2654`): built Release x64 targets cleanly (`Exit=0`, `3.95s`). (Earlier test run `2653` caught test assertion mismatch against `kMsgStopNotFoundPrefix`; fixed in `audio_hud_tests.cpp`.)
- Full CTest `2655` (no filter, 82 tests): `82/82` passed (`100%`, `20.89 sec`, `Exit=0`).

## Implemented (Turn 142)
- `Native/audio/sound_runtime.cpp`:
  - Added allocation-free `iequalsAscii()` and `hasHexPrefix()` helpers.
  - Hardened `parseDoubleToken()` to reject hex-float literals (`0x`/`0X`, with optional `+`/`-` sign) so decimal script parameters cannot accidentally accept C99 hex floats.
  - Hardened `parseBoolToken()` to trim leading/trailing ASCII whitespace and match case-insensitively while remaining `noexcept`.
- `Native/hud/hud_runtime.cpp`:
  - Added `iequalsAscii()` and `hasHexPrefix()` helpers.
  - Updated `parseBoolToken()` to trim ASCII whitespace and match case-insensitively without allocating a temporary `std::string`.
  - Updated `parseFloatToken()` to trim ASCII whitespace and reject hex-float literals (`0x`/`0X`, with optional `+`/`-` sign).
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with unit checks verifying `sound fade` rejects `0x1p0`, `-0x1p2`, and `0X1p0`, `HudRuntime` rejects hex-float `0x1p0` on `setclhuddepth` / `cl_huddepth`, and `HudRuntime` accepts mixed-case `cl_hud ON` / `cl_hud False`.

## Verification (Turn 142)
- Build `2657` (`Run-AudioHud.ps1 -Action build -Num 2657`): built Release x64 targets cleanly (`Exit=0`, `4.04s`). (Earlier build `2656` caught `HudConfig::enabled` vs `HudConfig::clHud` in the new test assertion; fixed in `audio_hud_tests.cpp`.)
- Full CTest `2658` (no filter, 82 tests): `82/82` passed (`100%`, `21.01 sec`, `Exit=0`).

## Implemented (Turn 143)
- `Native/audio/audio_bus.cpp`:
  - Added `hasHexPrefix()` helper and rejected hex-float literals (`0x`/`0X`, with optional `+`/`-` sign) in `parseFloatToken()` for parity with `sound_runtime.cpp` and `hud_runtime.cpp`.
- `Native/audio/script_audio.cpp`:
  - Added `hasHexPrefix()` helper and rejected hex-float literals in the string branch of `fieldAsFloat()` before allocating a temporary `std::string`.
- `Native/audio/weather_audio.cpp`:
  - Added `hasHexPrefix()` helper and rejected hex-float literals for both `minStr` and `maxStr` in `parseThunderValue()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with hex-float rejection checks for `AudioBusController` (`bus master 0x1p0`, `set duck -0x1p0`, `snd_music 0X1p0`), `parseWeatherAudioConfig` (`Thunder00`/`Thunder01` hex bounds), and `parseDinoAudio` (`DeathDropSoundDelay "0x1p0"`).

## Verification (Turn 143)
- Build `2659` (`Run-AudioHud.ps1 -Action build -Num 2659`): built Release x64 targets cleanly (`Exit=0`, `6.54s`).
- Full CTest `2660` (no filter, 82 tests): `82/82` passed (`100%`, `21.10 sec`, `Exit=0`).

## Implemented (Turn 144)
- `Native/audio/weather_audio.cpp`:
  - Rejected inverted thunder precipitation bounds (`minVal > maxVal`) in `parseThunderValue()` so unmatchable entries are dropped instead of silently polluting `WeatherAudioConfig::thunder`.
  - Normalized `elem.maxElements = elem.minElements` when `elem.maxElements < elem.minElements` in `parseWeatherAudioConfig()` after applying inheritance chain and element fields.
- `Native/tests/audio_hud_tests.cpp`:
  - Fixed the `kHexWeather` test fixture to use `object Weather` (so `parseThunderValue()` is actually exercised) and added assertions for inverted thunder bounds (`"0.8:0.2:[Weather:thunder_inv]"`) alongside a valid control (`"0.2:0.8:[Weather:thunder_ok]"`).
  - Added `WeatherElementInverted` (`MinElements 200`, `MaxElements 50`) normalization check verifying `maxElements == 200`.

## Verification (Turn 144)
- Build `2661` (`Run-AudioHud.ps1 -Action build -Num 2661`): built Release x64 targets cleanly (`Exit=0`, `4.69s`).
- Full CTest `2662` (no filter, 82 tests): `82/82` passed (`100%`, `20.98 sec`, `Exit=0`).

## Implemented (Turn 145)
- `Native/hud/hud_font.cpp`:
  - Guarded `BitmapFontAtlas::populateDigitsFromCatalog()` to return `0` immediately when `displayScale` is non-positive or non-finite, preventing zero-sized digit glyphs and clobbered fallback font metrics.
- `Native/hud/hud_screens.cpp`:
  - Sanitized `config.x`, `config.y`, `config.width`, `config.rowHeight`, and `config.iconSize` in `computeTsuKeyLegend()` to finite values (and non-negative for dimensions) so invalid inputs cannot emit NaN/Inf/negative bounds, sprites, or text coordinates.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks verifying `populateDigitsFromCatalog()` rejects `0.0f`, `-0.5f`, and `NaN` while preserving fallback line height, and `computeTsuKeyLegend()` produces finite non-negative bounds/sprites/texts on `NaN`/`Inf`/negative inputs.

## Verification (Turn 145)
- Build `2664` (`Run-AudioHud.ps1 -Action build -Num 2664`): built Release x64 targets cleanly (`Exit=0`, `3.91s`). (Initial build `2663` failed on missing `using namespace pp::hud;`, `addEntry`, and `near` helper in the new test blocks; fixed before `2664`.)
- Full CTest `2665` (no filter, 82 tests): `82/82` passed (`100%`, `20.59 sec`, `Exit=0`).

## Implemented (Turn 146)
- `Native/hud/hud_layout.cpp`:
  - Hardened `BitmapFontMetrics::measureTextWidth()` to clamp `glyphWidth` and `advanceX` to finite non-negative values and return `0.0f` if the computed width is negative or non-finite.
  - Sanitized `config.font.lineSpacing` and `config.font.glyphHeight` in `computeHudLayout()` to finite non-negative values before computing ammo, equipment, callbox, mission timer, binoculars range, and area-limitations text coordinates.
- `Native/hud/hud_callbox.cpp`:
  - Sanitized `anchors.hudCallbox` (`x`/`y` finite, `w`/`h` finite non-negative) plus `config.font.lineSpacing` and `config.font.glyphHeight` in `CallBoxState::buildLayout()` so invalid inputs cannot emit NaN/Inf/negative panel rects or text positions.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `measureTextWidth()` negative/NaN metric clamping, `computeHudLayout()` finite text coordinates under bad font metrics, and `CallBoxState::buildLayout()` anchor rect and text coordinate sanitization.

## Verification (Turn 146)
- Build `2666` (`Run-AudioHud.ps1 -Action build -Num 2666`): built Release x64 targets cleanly (`Exit=0`, `5.65s`).
- Full CTest `2667` (no filter, 82 tests): `82/82` passed (`100%`, `20.65 sec`, `Exit=0`).

## Implemented (Turn 147)
- `Native/hud/hud_optics.cpp`:
  - Sanitized `font.lineSpacing` with `std::isfinite` and `> 0.0f` in `OpticsState::buildOverlayLayout()` before clamping to `14.0f`, preventing `+Inf` line spacing from poisoning subsequent overlay text `y` coordinates.
- `Native/hud/hud_runtime.cpp`:
  - Guarded `HudRuntime::update()` to check `!std::isfinite(content.font.glyphWidth) || content.font.glyphWidth <= 0.0f` before falling back to `smallFont_.fallbackMetrics()`, and checked `std::isfinite(inputs.dialogElapsedSeconds)` before overriding `content.elapsedSeconds`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `OpticsState::buildOverlayLayout()` (`+Inf`/`NaN` `lineSpacing` falling back to `14.0f`) and `buildGameInfoPanel()` (finite bounds and text coordinates on negative `glyphWidth`, `NaN` `advanceX`, `+Inf` `lineSpacing`, `NaN` `elapsedSeconds`, and `+Inf` `trophyWeightKg`).

## Verification (Turn 147)
- Build `2668` (`Run-AudioHud.ps1 -Action build -Num 2668`): built Release x64 targets cleanly (`Exit=0`, `5.47s`).
- Full CTest `2669` (no filter, 82 tests): `82/82` passed (`100%`, `20.49 sec`, `Exit=0`).

## Implemented (Turn 148)
- `Native/hud/hud_runtime.hpp`:
  - Included `<cmath>` and sanitized `HudRuntime::setHudDepth()` to store `0.0f` for non-finite inputs.
- `Native/hud/hud_runtime.cpp`:
  - Added `finiteOr()` and `nonNegFinite()` helpers for HUD runtime state and diagnostic formatting.
  - Updated `HudRuntime::update()` to treat `NaN` health (`!(effective.vitals.health > 0.0f)`) as dead for optics/callbox/equipment reset, clamp `dtSec` to finite non-negative before `callBox_.update()`, fall back individual invalid `dialogContent.font` fields (`glyphWidth`, `glyphHeight`, `advanceX`, `lineSpacing`) to `smallFont_.fallbackMetrics()`, and emit `finiteOr(clHudDepth_)`.
  - Sanitized `formatStatus()`, `formatCvars()`, `formatAnchors()`, `formatFonts()`, `formatRadar()`, and `formatEquipment()` so mutated non-finite/negative `config()` fields or `clHudDepth_` do not leak `nan`/`inf`/negative values.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `HudRuntime::setHudDepth()`, `NaN` health reset, partial invalid `dialogContent.font` fallback, and `formatAnchors()`/`formatFonts()`/`formatRadar()` sanitization.

## Verification (Turn 148)
- Build `2670` (`Run-AudioHud.ps1 -Action build -Num 2670`): built Release x64 targets cleanly (`Exit=0`, `5.72s`).
- Full CTest `2671` (no filter, 82 tests): `82/82` passed (`100%`, `20.95 sec`, `Exit=0`).

## Implemented (Turn 149)
- `Native/audio/audio_mixer.hpp`:
  - Hardened `NullAudioBackend::setMasterGain()` to ignore non-finite values and clamp finite gains to `[0.0f, 4.0f]`.
- `Native/audio/audio_mixer.cpp`:
  - Added `sanitizeSpatialParams()` to sanitize non-finite positions, negative/non-finite `minDistance`/`maxDistance`/`rolloffFactor`/`baseGain`, and non-finite `playbackRate` (defaulting to `1.0f` instead of clamping `NaN` to `kMinPlaybackRate`).
  - Applied `sanitizeSpatialParams()` in `SoftwareAudioMixer::play()` and `updateVoiceParams()`.
  - Hardened `computeSpatialGains()` against `+Inf` `minDistance`/`maxDistance`/`rolloffFactor` and non-finite `listener.right` / pan dot products.
  - Hardened `SoftwareAudioMixer::setMasterGain()` to ignore non-finite values (consistent with `setOutputBalance()`).
- `Native/audio/sound_runtime.cpp`:
  - Added `finiteOr()` and `finiteOrDouble()` helpers.
  - Updated `SoundRuntime::update()` so `NaN` health (`!(snapshot.vitals.health > 0.0f)`) stops active CallBox and equipped-weapon loops (matching `HudRuntime::update()`).
  - Sanitized `formatSoundStatus()`, `formatQueuedSounds()`, `formatListenerStatus()`, and `formatSoundEmitters()` against non-finite fields.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `NullAudioBackend::setMasterGain()`, `computeSpatialGains()` (`+Inf` distances/right vector), `SoftwareAudioMixer::setMasterGain()`/`play()`, and `SoundRuntime::formatSoundStatus()`/`formatListenerStatus()`.

## Verification (Turn 149)
- Build `2672` (`Run-AudioHud.ps1 -Action build -Num 2672`): built Release x64 targets cleanly (`Exit=0`, `12.87s`).
- Full CTest `2673` (no filter, 82 tests): `82/82` passed (`100%`, `21.37 sec`, `Exit=0`).

## Implemented (Turn 150)
- `Native/audio/hud_audio_bridge.cpp`:
  - Audited `weather_audio.cpp`, `audio_bus.cpp`, and `hud_audio_bridge.cpp` for remaining non-finite and negative input handling.
  - Hardened `HudAudioDispatcher::diff()` to sanitize non-finite `viewerX`/`viewerZ` coordinates to `0.0f` before populating emitted `HudAudioEvent.params.position` (matching `computeListenerFromHud()`).
  - Hardened `HudAudioDispatcher::diff()` to treat `NaN` health as dead (`!(current.vitals.health > 0.0f)`) for both `isDead` and `lethal` checks (matching `HudRuntime::update()`, `SoundRuntime::update()`, and `evaluatePlayerProjectileDamage()`).
  - Confirmed `weather_audio.cpp` and `audio_bus.cpp` already guard non-finite/negative/hex-float inputs in public setters, `updateDuck()`, `updateElementCount()`, and `setActiveElement()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `HudAudioDispatcher::diff()` (`NaN` health treated as dead, non-finite position sanitized), `WeatherAudioController::updateElementCount()`/`setActiveElement()` (`NaN` `gainScale` preservation/clamp), and `AudioBusController::setBusGain()`/`updateDuck()` (negative/`NaN` clamping and `NaN` `dtSec` ignore).

## Verification (Turn 150)
- Build `2674` (`Run-AudioHud.ps1 -Action build -Num 2674`): built Release x64 targets cleanly (`Exit=0`, `5.24s`).
- Full CTest `2675` (no filter, 82 tests): `82/82` passed (`100%`, `20.34 sec`, `Exit=0`).

## Implemented (Turn 151)
- `Native/audio/sound_scene.cpp`:
  - Hardened `ScheduledSoundQueue::schedule()` to sanitize non-finite `params.position` coordinates to `0.0f` and non-finite or negative `params.baseGain` to `0.0f`.
  - Guarded `dino->deathDropSoundDelaySec` in `ScheduledSoundQueue::scheduleDinoDeathDrop()` with `std::isfinite()`.
- `Native/audio/audio_hud_session.cpp`:
  - Added `sanitizeVec3()` helper and applied it to `stasisMinePosition_` in `deployStasisMine()` and `params.position` in `detonateStasisMine()`.
  - Clamped negative `baitCount` and `mineCount` to `0` in `resetDeployables()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `ScheduledSoundQueue::scheduleDinoDeathDrop()` (`+Inf` delay, non-finite position and `baseGain`), `AudioHudSession::resetDeployables()` (negative counts clamped to `0`), and `AudioHudSession::deployStasisMine()` (non-finite `deployPosition` sanitized to `0`).

## Verification (Turn 151)
- Build `2676` (`Run-AudioHud.ps1 -Action build -Num 2676`): built Release x64 targets cleanly (`Exit=0`, `6s`).
- Full CTest `2677` (no filter, 82 tests): `82/82` passed (`100%`, `20.46 sec`, `Exit=0`).

## Implemented (Turn 152)
- `Native/audio/script_audio.cpp`:
  - Audited `wasapi_backend.cpp` (confirmed all public setters forward to `SoftwareAudioMixer` under `mixerMutex_`, and `floatToPcm16` guards `std::isfinite()`) and `script_audio.cpp`.
  - Added `trimAscii()` helper and hardened `applyEquipFields()` to validate `Sound_Use` / `Sound_NoAmmo` with `looksLikeSoundRef()` and non-empty `extractSoundStem()` so `none`/`null`/whitespace refs are ignored.
  - Hardened `applyDinoFields()` to extract and verify a non-empty stem before appending to `footSoundRefs`/`footSoundStems` and `splashSoundRefs`/`splashSoundStems`, preventing orphan empty-stem refs.
  - Hardened `applyProjectileCollisionFields()` to trim whitespace from `material` and reject blank, spaced, or `none`/`null` material keys.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `parseEquipAudio()` (`none`/`null`/whitespace refs), `parseDinoAudio()` (empty extracted stems), and `parseProjectileCollisionAudio()` (trimmed vs. blank/spaced material names).

## Verification (Turn 152)
- Build `2680` (`Run-AudioHud.ps1 -Action build -Num 2680`): built Release x64 targets cleanly (`Exit=0`, `5.53s`).
- Full CTest `2681` (no filter, 82 tests): `82/82` passed (`100%`, `21.19 sec`, `Exit=0`).

## Implemented (Turn 153)
- `Native/hud/hud_screens.cpp`:
  - Hardened `parseLayoutCommand()` to reject unexpected trailing tokens (`tokens.size() > 4`).
  - Guarded `HudScreenState::setBinocVisible()` with `std::isfinite(viewportW)` before selecting the high-res binoculars slot.
- `Native/hud/hud_layout.cpp`:
  - Clamped `snapshot.weapon.ammoInMag` and `snapshot.weapon.ammoReserve` to `>= 0` when formatting `hud_ammo_text` (matching `layoutNumericDigits()`).
  - Hardened `HudSpriteCatalog::normalizeStxStem()` to require `dash + 1 < s.size()` before stripping a leading `<digits>-` prefix so orphan prefixes like `"0123-.stx"` are preserved instead of becoming empty.
  - Used a per-entry `std::error_code entryEc;` in `HudSpriteCatalog::loadDirectory()` so a single entry error cannot poison the directory iterator error code.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `parseLayoutCommand()` trailing tokens, `HudScreenState::setBinocVisible()` on NaN viewport, negative ammo clamping in `computeHudLayout()`, and `HudSpriteCatalog::normalizeStxStem("0123-.stx")`.

## Verification (Turn 153)
- Build `2683` (`Run-AudioHud.ps1 -Action build -Num 2683`): built Release x64 targets cleanly (`Exit=0`, `4.54s`).
- Full CTest `2684` (no filter, 82 tests): `82/82` passed (`100%`, `21.22 sec`, `Exit=0`).

## Implemented (Turn 154)
- `Native/audio/audio_mixer.cpp`:
  - Used a per-entry `std::error_code entryEc;` in `AudioBank::loadDirectory()` so a single entry error cannot poison the directory iterator error code.
  - Guarded `std::fmod` and overflow in `SoftwareAudioMixer::setStemPositionSec()` and `setVoicePositionSec()` with `std::isfinite()` so extreme finite `seconds` values cannot overflow `seconds * sampleRate` into `NaN` via `fmod`.
- `Native/hud/hud_callbox.cpp`:
  - Hardened `CallBoxState::executeCommand()` to reject unexpected trailing tokens (`usecallbox` > 2 tokens, `callbox select` != 3 tokens, other `callbox` actions != 2 tokens).
  - Moved `anchorRect` sanitization ahead of the hidden early return in `CallBoxState::buildLayout()` so hidden layouts never expose NaN or negative anchor dimensions.
- `Native/hud/hud_optics.cpp`:
  - Hardened `evaluateEquipUseGate()` with `std::isfinite()` checks for `cooldownTimer`/`cooldownMin` (returns `BlockedCooldown`) and `currentEnergy`/`energyCost` (returns `BlockedLowEnergy`), matching `isEquipUseBlocked()`.
  - Changed `eff <= 0.0f` to `!(eff > 0.0f)` in `OpticsState::effectiveZoomFactor()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks covering `setVoicePositionSec()` overflow/loop safety, `CallBoxState::executeCommand()` trailing token rejection, `CallBoxState::buildLayout()` hidden anchor sanitization, and `evaluateEquipUseGate()` NaN cooldown/energy blocking.

## Verification (Turn 154)
- Build `2685` (`Run-AudioHud.ps1 -Action build -Num 2685`): built Release x64 targets cleanly (`Exit=0`, `7.27s`).
- Full CTest `2686` (no filter, 82 tests): `82/82` passed (`100%`, `21.65 sec`, `Exit=0`).

## Implemented (Turn 155)
- `Native/audio/sound_runtime.cpp`:
  - Guarded `linearToMillibels(gains.attenuation)` with `std::isfinite()` in `SoundRuntime::formatSpatialProbe()` before casting to `int` (falling back to `-10000`).
  - Hardened `sound range` in `SoundRuntime::executeConsoleCommand()` to reject negative `minDist`, inverted `maxDist <= minDist`, and non-positive `rolloff`.
  - Wrapped `v.baseGain * v.gains.attenuation`, `v.playbackRate`, `posSec`, `v.gains.distance`, `v.gains.pan`, `v.position.*`, `v.minDistance`, `v.maxDistance`, `v.rolloffFactor`, and `backend_.masterGain()` with `finiteOr()`/`finiteOrDouble()` in `sound info`, `sound mute`, and `sound master` output formatting.
- `Native/audio/sound_scene.cpp`:
  - Sanitized `minDistance`, `maxDistance`, and `rolloffFactor` in `ScheduledSoundQueue::schedule()` so NaN or non-positive range/rolloff inputs fall back safely to positive defaults.
- `Native/hud/hud_font.cpp`:
  - Hardened `BitmapFontAtlas::layoutTextBox()` to reject negative `bounds.w` or `bounds.h` alongside non-finite rectangles, setting `truncated = !text.empty()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `sound range` negative/inverted/zero-rolloff rejection, `ScheduledSoundQueue::schedule()` NaN/negative range and rolloff sanitization, and `BitmapFontAtlas::layoutTextBox()` negative width/height rejection.

## Verification (Turn 155)
- Build `2688` (`Run-AudioHud.ps1 -Action build -Num 2688`): built Release x64 targets cleanly (`Exit=0`, `4.49s`). (Initial run `2687` failed due to test constructor mismatch, fixed before `2688`.)
- Full CTest `2689` (no filter, 82 tests): `82/82` passed (`100%`, `21.14 sec`, `Exit=0`).

## Implemented (Turn 156)
- `Native/audio/audio_mixer.cpp`:
  - Guarded `v.frameCursor` in `SoftwareAudioMixer::mixFloat()` against non-finite or negative values before casting to `std::size_t` and after `std::fmod` wrap.
- `Native/audio/wasapi_backend.cpp`:
  - Rejected zero `mixRate` or zero `mixChannels_` returned by `IAudioClient::GetMixFormat` in `WasapiAudioBackend::initialize()` (freeing `mixFmt` and shutting down cleanly) and guarded `mixChannels_ == 0` at entry to `WasapiAudioBackend::renderLoop()`.
- `Native/hud/hud_runtime.cpp`:
  - Hardened cvar assignment parsing in `HudRuntime::executeConsoleCommand()` to enforce exact token arity (`tokens.size() != keyIdx + 2`), rejecting trailing tokens on `<cvar> <value>`, `set <cvar> <value>`, and `set cl_scopeindex <value>`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `HudRuntime::executeConsoleCommand()` trailing token and non-finite/hex float rejection, `SoftwareAudioMixer::play()` zero-sample-rate clip rejection, and `SoftwareAudioMixer::mixFloat(0, ...)` safety.

## Verification (Turn 156)
- Build `2690` (`Run-AudioHud.ps1 -Action build -Num 2690`): built Release x64 targets cleanly (`Exit=0`, `7.29s`).
- Full CTest `2691` (no filter, 82 tests): `82/82` passed (`100%`, `20.82 sec`, `Exit=0`).

## Implemented (Turn 157)
- `Native/audio/weather_audio.cpp`:
  - Audited `weather_audio.cpp` and trimmed whitespace from `name` and `parent` when splitting SSS object headers on `:` in `parseWeatherAudioConfig()`.
  - Reset `currentLoopMillibels_`, `currentLoopGain_`, and `currentGainScale_` in `WeatherAudioController::setActiveElement()` when `backend.play()` returns `kInvalidVoice`, matching `stopLoop()` so failed starts leave no stale loop gain state.
- `Native/audio/audio_bus.cpp`:
  - Audited all numeric/string parsing and trailing-token checks; confirmed `executeCommand()` already enforces exact token arity and `parseFloatToken()` rejects empty, leading-whitespace, hex-float, overflowing, and non-finite inputs.
- `Native/audio/hud_audio_bridge.cpp`:
  - Upper-clamped `gainScale`/`gain` to `[0.0f, 1.0f]` in `dispatchCallBoxEvents()`, `WeaponLoopController::update()`, `WeaponLoopController::updateGain()`, and `dispatchPlayerSoundSlots()` for consistency with `weather_audio.cpp` and `audio_bus.cpp`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `WeatherAudioController::setActiveElement()` reset on failed `backend.play()`, `AudioBusController::executeCommand()` trailing-token and non-finite/hex-float rejection, and `gainScale`/`gain` upper-clamping to `1.0f` across `WeaponLoopController`, `dispatchCallBoxEvents()`, and `dispatchPlayerSoundSlots()`.

## Verification (Turn 157)
- Build `2692` (`Run-AudioHud.ps1 -Action build -Num 2692`): built Release x64 targets cleanly (`Exit=0`, `5.97s`).
- Full CTest `2693` (no filter, 82 tests): `82/82` passed (`100%`, `19.98 sec`, `Exit=0`).

## Implemented (Turn 158)
- `Native/audio/sound_scene.cpp`:
  - Factored `sanitizeSpatialParams()` using `std::nextafter(p.minDistance, +inf)` fallback so huge `minDistance` values (e.g. `1e38f`, where `minDistance + 1.0f` rounds away in float32) preserve the `maxDistance > minDistance` invariant.
  - Applied `sanitizeSpatialParams()` both in `ScheduledSoundQueue::schedule()` and to the result of `paramsTransform` in `ScheduledSoundQueue::tick()` so a transform returning NaN/negative values cannot poison the mixer.
- `Native/audio/audio_hud_session.cpp`:
  - Hardened `computeSfxAreaGain()` against non-finite/negative `baseScale` or bus gain and clamped the returned gain to `[0.0f, 1.0f]` for consistency with `hud_audio_bridge.cpp`, `weather_audio.cpp`, and `audio_bus.cpp`.
  - Audited `AudioHudSession::step()`, `reclaimDinoBait()`, `reclaimStasisMine()`, `detonateStasisMine()`, `applyPlayerProjectileHit()`, and `executeConsoleCommand()`; confirmed exact token arity on `session` commands and consistent death-state teardown. (Left `stats_.deployablesReclaimed` counting all calls as asserted by existing tests.)
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `ScheduledSoundQueue` huge `minDistance` + NaN `paramsTransform` sanitization and `AudioHudSession::executeConsoleCommand()` trailing-token rejection.

## Verification (Turn 158)
- Build `2694` (`Run-AudioHud.ps1 -Action build -Num 2694`): built Release x64 targets cleanly (`Exit=0`, `6.29s`).
- Full CTest `2695` (no filter, 82 tests): `82/82` passed (`100%`, `20.46 sec`, `Exit=0`).

## Implemented (Turn 159)
- `Native/audio/sound_runtime.cpp`:
  - Factored `sanitizeEmitterDistances()` with `std::nextafter(minDistance, +inf)` fallback and applied it in both `SoundRuntime::addEmitter()` and `SoundRuntime::registerMapSoundEmitter()`, keeping `maxDistance > minDistance` even when `minDistance >= 120.0f` or `1e38f`.
  - Added `safeBusScale()` and applied it in `SoundRuntime::ambientGainScale()` and `SoundRuntime::sfxGainScale()` to sanitize non-finite/negative bus gains and clamp the returned scale to `[0.0f, 1.0f]`.
  - Updated `SoundRuntime::reset()` to call `backend_.stopAll()` (stopping standalone voices not owned by emitters/loops) and restore `attenuationModel_` (`InverseClamped`) and `cull3DAt400_` (`false`) to defaults.
- `Native/hud/hud_layout.cpp`:
  - Audited numeric formatting and clamping helpers (`hud_time`, `layoutNumericDigits`, `windDirectionCardinal`, `measureTextWidth`, `hud_ammo_text`, `areaLimitations`); confirmed finite checks and bounds clamping are already consistent.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `SoundRuntime::addEmitter()` and `registerMapSoundEmitter()` huge/invalid distance sanitization and `SoundRuntime::reset()` standalone-voice cleanup and default restoration.

## Verification (Turn 159)
- Build `2696` (`Run-AudioHud.ps1 -Action build -Num 2696`): built Release x64 targets cleanly (`Exit=0`, `6.63s`).
- Full CTest `2697` (no filter, 82 tests): `82/82` passed (`100%`, `20.79 sec`, `Exit=0`).

## Implemented (Turn 160)
- `Native/audio/sound_runtime.cpp`:
  - Hardened `SoundRuntime::loadMapSoundEmitters()` to reject non-positive `maxDist`, negative `minDist`, negative `intervalSec`, and negative `gain` with `kMsgErrorLoadingEmitterPrefix` errors, and forward `registerMapSoundEmitter()` error messages (e.g. quoted empty id/cue) into `outErrors`.
  - Hardened `SoundRuntime::executeConsoleCommand()` `parseAndPlay()` to reject trailing arguments beyond `[x y z] [gain] [loop]` and return usage messages for invalid arity (`argCount == 2` or `> 5`).
  - Updated `sound stop <stem>` to prune stale `callBoxLoopVoice_`, `weather_.loopVoice()`, `weaponLoop_.activeVoice()`, and emitter `activeVoice` handles and call `syncActiveEmitterCount()` immediately.
  - Wrapped `sound meter` peak/RMS values and `sound balance` output with `finiteOr(..., 0.0f)` for consistency with `formatSoundStatus()` and `formatQueuedSounds()`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `loadMapSoundEmitters()` empty-id and negative-value rejection, `sound play` trailing-token rejection, and `sound stop <stem>` immediate `activeEmitters` pruning.

## Verification (Turn 160)
- Build `2698` (`Run-AudioHud.ps1 -Action build -Num 2698`): built Release x64 targets cleanly (`Exit=0`, `6.72s`).
- Full CTest `2699` (no filter, 82 tests): `82/82` passed (`100%`, `21.11 sec`, `Exit=0`).

## Implemented (Turn 161)
- `Native/audio/sound_runtime.cpp`:
  - Audited `sound fade`, `sound range`, and `Native/hud/hud_runtime.cpp` console commands for negative-value, non-finite, and arity gaps.
  - Extracted shared `pruneDeadLoopVoices()` helper inside `SoundRuntime::executeConsoleCommand()` and reused it across `sound stop <stem>` and `sound fade ... stop` so stale `callBoxLoopVoice_`, `weather_.loopVoice()`, `weaponLoop_.activeVoice()`, and emitter `activeVoice` handles are pruned immediately.
  - Hardened `sound fade` to return `Usage: sound fade <all|id|stem> <gain> <sec> [stop|0|1]` for invalid `stopAtEnd`, non-finite `targetGain`, or negative/non-finite `durationSec` (while preserving clamping of negative `targetGain` to `0.0f`), and to return `false` with `kMsgStopNoSounds` when `sound fade all` is invoked with zero active voices.
  - Hardened `sound range` to check `std::isfinite()` on `minDist`, `maxDist`, and `rolloff` and return `Usage: sound range <all|id|stem> <min> <max> [rolloff]` on invalid parameter combinations instead of `kMsgStopNotFoundPrefix`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks for `sound fade all` idle rejection, `sound fade` usage errors (non-finite gain, negative duration, invalid stop token), `sound range` usage errors (negative `minDist`, `maxDist <= minDist`, non-positive `rolloff`, `+inf` `maxDist`), and `sound fade <stem> 0 0 stop` immediate `activeEmitters` pruning.

## Verification (Turn 161)
- Build `2702` (`Run-AudioHud.ps1 -Action build -Num 2702`): built Release x64 targets cleanly (`Exit=0`, `6.84s`). (Earlier test run `2701` caught existing negative-gain clamping expectation on `sound fade all`; restored negative `targetGain` clamping before `2702`.)
- Full CTest `2703` (no filter, 82 tests): `82/82` passed (`100%`, `22.37 sec`, `Exit=0`).

## Implemented (Turn 162)
- `Native/audio/sound_runtime.cpp`:
  - Audited `sound rate`, `sound gain`, `sound loop`, `sound pos`, `sound 3d`, and `sound seek` console commands for error-message symmetry.
  - Replaced fall-through `kMsgStopNotFoundPrefix` errors on invalid numeric/boolean arguments with early-return usage messages:
    - `Usage: sound rate <all|id|stem> <rate>`
    - `Usage: sound gain <all|id|stem> <gain>`
    - `Usage: sound loop <all|id|stem> <0|1|on|off>`
    - `Usage: sound pos <all|id|stem> <x> <y> <z>`
    - `Usage: sound 3d <all|id|stem> <0|1|on|off>`
    - `Usage: sound seek <all|id|stem> <sec>`
  - Preserved existing clamping semantics (`sound seek` clamps negative seconds to `0.0`, `sound rate` clamps to `[kMinPlaybackRate, kMaxPlaybackRate]`, `sound gain` clamps to `[0.0f, 2.0f]`).
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks asserting all 6 commands return their `Usage: sound <cmd>` message on invalid/non-finite numeric or boolean arguments.

## Verification (Turn 162)
- Build `2704` (`Run-AudioHud.ps1 -Action build -Num 2704`): built Release x64 targets cleanly (`Exit=0`, `7s`).
- Full CTest `2705` (no filter, 82 tests): `82/82` passed (`100%`, `20.33 sec`, `Exit=0`).

## Implemented (Turn 163)
- `Native/audio/sound_runtime.cpp`:
  - Audited `playsound` / `sound play`, `mapsoundremove` / `mapsounddel`, `mapsoundactive`, `sound format`, `sound probe`, and `sound error` console commands for usage-message symmetry on invalid arity, numeric, or boolean arguments.
  - Updated `parseAndPlay()` to emit `Usage: PLAY <cue|stem> [x y z] [gain] [loop]` on missing cue/stem, invalid/non-finite coordinates, invalid/non-finite gain, or invalid loop token, and allowed `sound play` with `< 3` tokens to enter `parseAndPlay(2)` instead of falling through to `buses_.executeCommand()`.
  - Added early-return usage messages for `mapsoundremove` (`Usage: mapsoundremove <id>`), `mapsoundactive` (`Usage: mapsoundactive <id> <0|1|on|off>`), `sound format` (`Usage: sound format [rate channels bits]`), `sound probe` (`Usage: sound probe <stem> <dist> [panX]`), and `sound error` (`Usage: sound error [code]`).
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with regression checks asserting usage messages for all 6 command families on invalid arity, non-finite numeric, or invalid boolean arguments.

## Verification (Turn 163)
- Build `2706` (`Run-AudioHud.ps1 -Action build -Num 2706`): built Release x64 targets cleanly (`Exit=0`, `7.17s`).
- Full CTest `2707` (no filter, 82 tests): `82/82` passed (`100%`, `21.25 sec`, `Exit=0`).

## Implemented (Turn 164)
- `Native/audio/sound_runtime.cpp`:
  - Audited single-arg / arity-checked `sound` diagnostic subcommands (`driver`, `duration`, `format`, `buffer`, `3dbuffer`, `probe`, `error`, `wave`, `waveload`, `waveconvert`, `wavechunks`, `emitterpath`) and `set` / cvar handlers (`sound`, `sound3d`/`3dsound`/`snd_3denabled`, `snd_3dsoftware`, `snd_3dresolution`, `ambisounds`, `ambientanimals`).
  - Added early-return `Usage: ...` messages on wrong arity for all 12 `sound` diagnostic subcommands while preserving `sound <0|1|on|off>` fall-through to the cvar block.
  - Added explicit `Usage: <cvar> <0|1|on|off>` / `Usage: snd_3dresolution <int>` error messages for invalid boolean or integer cvar values instead of silent `false` returns or fall-through.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with 18 regression assertions covering the diagnostic subcommand arity checks and `set`/cvar validation errors.

## Verification (Turn 164)
- Build `2708` (`Run-AudioHud.ps1 -Action build -Num 2708`): built Release x64 targets cleanly (`Exit=0`, `7.03s`).
- Full CTest `2709` (no filter, 82 tests): `82/82` passed (`100%`, `20.78 sec`, `Exit=0`).


## Implemented (Turn 165)
- `Native/audio/audio_bus.cpp`:
  - Added consistent `Usage: ...` error messages on wrong arity, unknown bus names, and invalid/non-finite numeric values across `set`, `interfacemusic`, `snd_music`, `bus`, and `duck`, plus `Unknown audio bus command: <key>` fallback.
- `Native/hud/hud_runtime.cpp`:
  - Added consistent `Usage: ...` error messages on wrong arity across `hud` subcommands (`help`, `status`, `stats`, `anchors`, `fonts`, `screens`, `cvars`, `audit`, `optics`, `callbox`, `crosshair`, `radar`, `equipment`, `sprites`, `sprite`), `layout`, `callbox`/`usecallbox`, `usestasismine`/`usebait`, optics commands (`setbinoc`, `setscope`, `setscopefov`, `usebinoculars`, `usenightvision`, `usethermal`, `usescope`, `cl_scopeindex`), and `[set]` cvar handlers (`cl_hud`, `cl_ammostring`, `cl_showwind`, `cl_lgunimage`, `cl_huddepth`, `cl_fov`, `tsu_key`, `cl_scopeindex`), plus unknown subcommand/command error messages.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with 31 regression assertions covering `AudioBusController::executeCommand` and `HudRuntime::executeConsoleCommand` usage-error symmetry (including `hud.optics().unloadScope()` before asserting `usescope 1` rejection).

## Verification (Turn 165)
- Build `2710` (`Run-AudioHud.ps1 -Action build -Num 2710`): built Release x64 targets cleanly (`Exit=0`, `7.04s`).
- CTest `2711` failed 1/82 (`usescope 1` assertion because `OpticsState::hasScopeLoaded_` defaults to `true`); fixed test to call `hud.optics().unloadScope()` first.
- Build `2712` (`Run-AudioHud.ps1 -Action build -Num 2712`): built Release x64 targets cleanly (`Exit=0`, `5.07s`).
- Full CTest `2713` (no filter, 82 tests): `82/82` passed (`100%`, `20.81 sec`, `Exit=0`).


## Implemented (Turn 166)
- `Native/hud/hud_callbox.hpp`, `Native/hud/hud_callbox.cpp`:
  - Added optional `std::string* outMessage = nullptr` parameter to `CallBoxState::executeCommand`.
  - Emits clear `Usage: ...`, `Unknown callbox command/action/target`, `Callbox has no targets`, and `Callbox is not calling` messages instead of silent `false` returns.
- `Native/hud/hud_optics.hpp`, `Native/hud/hud_optics.cpp`:
  - Added optional `std::string* outMessage = nullptr` parameter to `OpticsState::executeConsoleCommand`.
  - Added strict excess-arity checks across all 10 optics commands (`setbinoc`, `setscope`, `setscopefov`, `usebinoculars`, `usenightvision`, `usethermal`, `loadscope`, `usescope`, `unusescope`, `cl_scopeindex`) while preserving `std::atoi()` parsing on `setscopefov` for `SDECrosshair::vtable[2]` parity.
  - Rejected unrecognized third-arg mode tokens on `setbinoc` (only bool or `nightvision` allowed) and added `usescope requires loaded scope` / `Unknown optics command: <cmd>` error messages.
- `Native/hud/hud_screens.hpp`, `Native/hud/hud_screens.cpp`:
  - Added optional `std::string* outMessage = nullptr` parameter to `HudScreenState::executeCommand` reporting `Usage: layout s|h|sm <layer> [target]` and `Unknown layout slot: <layer> <target>`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testNonFiniteAndParseHardening()` with 32 regression assertions covering direct `CallBoxState::executeCommand`, `OpticsState::executeConsoleCommand`, and `HudScreenState::executeCommand` `outMessage` and excess-arity symmetry.

## Verification (Turn 166)
- Build `2714` failed due to unqualified `CallBoxState`/`HudScreenState`/`OpticsState` inside `testNonFiniteAndParseHardening()`; qualified with `pp::hud::`.
- Build `2715` (`Run-AudioHud.ps1 -Action build -Num 2715`): built Release x64 targets cleanly (`Exit=0`, `5.42s`).
- Full CTest `2716` (no filter, 82 tests): `82/82` passed (`100%`, `20.91 sec`, `Exit=0`).


## Implemented (Turn 167)
- `Native/audio/audio_hud_session.cpp`:
  - Added `outMessage` error reporting for `session` unknown subcommands (`Unknown session subcommand: <sub>`) and excess arity (`Usage: session [status|stats|audit|help|?|reset]`), plus early empty-command guard.
  - Prevented `HudRuntime::executeConsoleCommand` from overwriting specific `SoundRuntime` usage/error messages when both delegates fail (falling back to `hudMsg` only when `soundMsg` is empty or starts with `Unknown audio bus command:`).
- `Native/hud/hud_runtime.cpp`:
  - Forwarded `outMessage` through to `HudScreenState::executeCommand`, `CallBoxState::executeCommand`, and `OpticsState::executeConsoleCommand` (including `set cl_scopeindex`), keeping generic `Usage:` strings only as empty-message fallbacks.
- `Native/tests/audio_hud_tests.cpp`:
  - Updated 3 existing `HudRuntime` assertions to expect the forwarded delegate messages (`Unknown callbox action: bogus`, `usescope requires loaded scope`, `Usage: cl_scopeindex <int>`).
  - Added regression assertions verifying `HudRuntime` delegate forwarding and `AudioHudSession` `session` subcommand/arity errors, `SoundRuntime` error preservation (`sound format 44100 extra`), `layout` error forwarding, and `HudRuntime` unknown-command fallback (`totallyunknown 1`).

## Verification (Turn 167)
- Build `2720` (`Run-AudioHud.ps1 -Action build -Num 2720`): built Release x64 targets cleanly (`Exit=0`, `6.85s`).
- CTest `2721` failed 6/82 in `audio_hud_synthetic` (3 outdated generic-fallback assertions, missing `unloadScope()` on new `hr` test, `sound status extra` non-existent subcommand, and 1-token `totallyunknown` hitting arity usage); updated expectations in `audio_hud_tests.cpp`.
- Build `2722` (`Run-AudioHud.ps1 -Action build -Num 2722`): built Release x64 targets cleanly (`Exit=0`, `5.49s`).
- Full CTest `2723` (no filter, 82 tests): `82/82` passed (`100%`, `21.02 sec`, `Exit=0`).

## Turn 168 — `SoundRuntime` Subcommand Arity & Usage Symmetry
- **Changed**:
  - `Native/audio/sound_runtime.cpp`: Added explicit arity checks and `Usage:` messages for all remaining `sound` subcommands (`help`/`?`, `cleanup`/`reset`, `listener`, `drivers`, `caps`, `show`, `showemitter`, `queued`, `list`/`bank`, `stats`, `stop`, `pause`/`resume`, `rate`, `gain`, `fade`, `loop`, `pos`, `3d`, `range`, `seek`, `info`, `mute`, `master`, `meter`, `limiter`, `balance`, `mono`, `atten`, `cull3d`) so malformed calls never silently fall through to the `sound` bool cvar or `AudioBusController`.
  - `Native/tests/audio_hud_tests.cpp`: Added 32 regression assertions covering missing/excess arity and invalid sub-args across every hardened `sound` subcommand.
- **Verification**:
  - Build `2724`: failed (`C2661` in new test — `SoundRuntime` takes 1 arg `backend`).
  - Build `2725`: Release x64 succeeded cleanly (`Exit=0`, `5.6s`).
  - Full CTest `2726`: `82/82` passed (`100%`, `20.70 sec`, `Exit=0`).

## Turn 169 — Top-Level Sound Command & `mapsound` Hardening
- **Changed**:
  - `Native/audio/sound_runtime.cpp`:
    - Added explicit excess-arity `Usage:` checks for top-level `show`, `showemitter`, `stopsound`, `mapsoundclear`, `mapsoundcheck`, `soundlist`, and `soundbank` so malformed calls no longer fall through to `AudioBusController::executeCommand`.
    - Hardened `mapsound` / `mapsoundloop` console dispatch to reject `> 10` tokens and multi-line command strings with explicit `Usage:` messages, and guaranteed `outMessage` is populated whenever returning `false`.
    - Added an explicit `Unknown sound subcommand: <subcmd> (try: sound help)` return for unknown multi-token `sound` commands (`tokens.size() >= 3`).
  - `Native/tests/audio_hud_tests.cpp`: Added 11 regression assertions covering excess arity on top-level sound commands, `mapsound`/`mapsoundloop` excess arity and multi-line rejection, and unknown multi-token `sound` subcommand messaging.
- **Verification**:
  - Build `2727`: Release x64 succeeded cleanly (`Exit=0`, `8.13s`).
  - Full CTest `2728`: `82/82` passed (`100%`, `21.40 sec`, `Exit=0`).

## Turn 170 — `AudioBusController` & `SoundRuntime` `set`/Cvar Arity Hardening
- **Changed**:
  - `Native/audio/audio_bus.cpp`:
    - Rejected multi-line commands (`\r`/`\n`) in `AudioBusController::executeCommand` with `"Single-line audio bus command required."`.
    - Populated `outMessage` with `"Usage: [set] <interfacemusic|snd_music|bus|duck> <value>"` on empty/whitespace input instead of returning `false` silently.
  - `Native/audio/sound_runtime.cpp`:
    - Handled bare `set` with an explicit `Usage: set <...>` message.
    - Hardened `set`-prefixed and bare sound cvar dispatch (`sound`, `sound3d`/`3dsound`/`snd_3denabled`, `snd_3dsoftware`, `snd_3dresolution`, `ambisounds`, `ambientanimals`/`snd_ambientanimals`) so missing values and excess arity return each cvar's own `Usage:` message instead of falling through to `AudioBusController::executeCommand`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 15 regression assertions covering bare `set`, missing/excess arity on sound cvars (bare and `set`-prefixed), and `AudioBusController` empty/multi-line rejection.
- **Verification**:
  - Build `2729`: Release x64 succeeded cleanly (`Exit=0`, `8.28s`).
  - Full CTest `2730`: `82/82` passed (`100%`, `20.99 sec`, `Exit=0`).

## Turn 171 — `SoundRuntime` & `AudioHudSession` Empty/Multi-Line Command Symmetry
- **Changed**:
  - `Native/audio/sound_runtime.cpp`:
    - Populated `outMessage` with `"Empty sound command (try: sound help)"` on empty/whitespace input in `SoundRuntime::executeConsoleCommand`.
    - Rejected multi-line commands (`\r`/`\n`) at the top of `SoundRuntime::executeConsoleCommand` with `"Single-line sound command required."` for all commands except `mapsound`/`mapsoundloop`.
    - Extended `mapsound`/`mapsoundloop` multi-line guard to reject `\r` as well as `\n` with each command's exact `Usage:` message.
  - `Native/audio/audio_hud_session.cpp`:
    - Populated `outMessage` with `"Empty command (try: session help)"` on empty/whitespace input in `AudioHudSession::executeConsoleCommand`.
    - Rejected multi-line commands (`\r`/`\n`) in `AudioHudSession::executeConsoleCommand` with `"Single-line session command required."` for all commands except `mapsound`/`mapsoundloop` (which still delegate to `SoundRuntime` and preserve their `Usage:` messages).
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 11 regression assertions covering empty/whitespace input, LF/CRLF/CR multi-line rejection on `SoundRuntime` and `AudioHudSession`, and preserved `Usage:` errors on `mapsound`/`mapsoundloop`.
- **Verification**:
  - Build `2732`: Release x64 succeeded cleanly (`Exit=0`, `5.88s`).
  - Full CTest `2733`: `82/82` passed (`100%`, `21.80 sec`, `Exit=0`).

## Turn 172 — HUD Command Parsers Empty/Multi-Line Symmetry
- **Changed**:
  - `Native/hud/hud_runtime.cpp`:
    - Populated `outMessage` with `"Empty HUD command (try: hud help)"` on empty/whitespace input in `HudRuntime::executeConsoleCommand`.
    - Rejected multi-line commands (`\r`/`\n`) at the top of `HudRuntime::executeConsoleCommand` with `"Single-line HUD command required."`.
  - `Native/hud/hud_callbox.cpp`:
    - Rejected multi-line commands (`\r`/`\n`) in `CallBoxState::executeCommand` with `"Single-line callbox command required."`.
  - `Native/hud/hud_optics.cpp`:
    - Rejected multi-line commands (`\r`/`\n`) in `OpticsState::executeConsoleCommand` with `"Single-line optics command required."`.
  - `Native/hud/hud_screens.cpp`:
    - Rejected multi-line commands (`\r`/`\n`) in `HudScreenState::executeCommand` with `"Single-line layout command required."`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 11 regression assertions covering empty/whitespace input and LF/CRLF/CR multi-line rejection across `HudRuntime`, `CallBoxState`, `OpticsState`, and `HudScreenState`.
- **Verification**:
  - Build `2734`: Release x64 succeeded cleanly (`Exit=0`, `8.86s`).
  - Full CTest `2735`: `82/82` passed (`100%`, `21.38 sec`, `Exit=0`).

## Turn 173 — `HudRuntime` & `parseLayoutCommand` Raw Newline Rejection
- **Changed**:
  - `Native/hud/hud_runtime.cpp`:
    - Moved the `find_first_of("\r\n")` check ahead of `trimAscii(command)` in `HudRuntime::executeConsoleCommand` so leading/trailing `\r`/`\n` (e.g. `"hud help\n"`, `"\rhud status"`, `"   \r\n   "`) are rejected with `"Single-line HUD command required."` instead of being trimmed away.
  - `Native/hud/hud_screens.cpp`:
    - Rejected `\r`/`\n` at the top of `parseLayoutCommand` and removed `\r`/`\n` from its token delimiters so direct callers get the same single-line guarantee as `HudScreenState::executeCommand`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 6 regression assertions covering trailing/leading/whitespace-only `\r`/`\n` in `HudRuntime::executeConsoleCommand` and embedded/trailing `\r`/`\n` in `parseLayoutCommand`.
- **Verification**:
  - Build `2736`: Release x64 succeeded cleanly (`Exit=0`, `7.74s`).
  - Full CTest `2737`: `82/82` passed (`100%`, `20.79 sec`, `Exit=0`).

## Turn 174 — `SoundRuntime` & `AudioHudSession` Whitespace-Only Newline Rejection
- **Changed**:
  - `Native/audio/sound_runtime.cpp`:
    - In `SoundRuntime::executeConsoleCommand`, detected `\r`/`\n` via `find_first_of("\r\n")` before returning the empty-command error so whitespace-only newline inputs (`"   \r\n   "`, `"\n"`, `"\r"`) return `"Single-line sound command required."` while preserving the multi-line `mapsound`/`mapsoundloop` exemption.
  - `Native/audio/audio_hud_session.cpp`:
    - Applied the same fix in `AudioHudSession::executeConsoleCommand` so whitespace-only newline inputs return `"Single-line session command required."` instead of `"Empty command (try: session help)"`, while preserving `mapsound`/`mapsoundloop` handling.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 10 regression assertions verifying whitespace-only CRLF/bare LF/bare CR rejection across `SoundRuntime`, `AudioHudSession`, `AudioBusController`, `CallBoxState`, `OpticsState`, and `HudScreenState`.
- **Verification**:
  - Build `2738`: Release x64 succeeded cleanly (`Exit=0`, `9.18s`).
  - Full CTest `2739`: `82/82` passed (`100%`, `21.33 sec`, `Exit=0`).

## Turn 175 — CR-Only Line Ending Handling in `loadMapSoundEmitters` & `BitmapFontAtlas`
- **Changed**:
  - `Native/audio/sound_runtime.cpp`:
    - Updated `SoundRuntime::loadMapSoundEmitters` to split on `find_first_of("\r\n", pos)` and advance by 2 for `\r\n` or 1 for bare `\r` / `\n`, so CR-only configs split properly and preserve exact line numbers across blank CR lines.
  - `Native/hud/hud_font.cpp`:
    - Updated `BitmapFontAtlas::measureTextWidth` to treat bare `\r`, `\r\n`, and `\n` consistently as line breaks instead of ignoring `\r`.
    - Updated `BitmapFontAtlas::wrapLines` to split on `find_first_of("\r\n", pos)` and advance by 2 for `\r\n` or 1 for bare `\r` / `\n`, removing the trailing-CR-only strip.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 7 regression assertions covering mixed CR-only/CRLF/LF emitter configs, CR-only blank-line error numbering, and `BitmapFontAtlas::measureTextWidth` / `wrapLines` handling of bare CR, CRLF, and LF.
- **Verification**:
  - Build `2741`: Release x64 succeeded cleanly (`Exit=0`, `5.87s`).
  - Full CTest `2742`: `82/82` passed (`100%`, `21.18 sec`, `Exit=0`).

## Turn 176 — Optics & Audio Parser Symmetry Hardening
- **Changed**:
  - `Native/hud/hud_optics.cpp`:
    - Added `trimAscii()` helper and updated `parseBoolInt()` and `parseInt()` to trim leading/trailing ASCII whitespace before matching/parsing.
    - Updated `parseInt()` to accept optional leading `'+'` sign in addition to `'-'` (matching `sound_runtime.cpp`'s `parseIntToken`), while rejecting empty, sign-only, non-digit, and `INT32` overflow/underflow values.
  - `Native/audio/script_audio.cpp`:
    - Moved `trimAscii()` above `fieldAsFloat()` and reused it instead of duplicating inline whitespace trimming.
  - `Native/audio/weather_audio.cpp`:
    - Trimmed parent names on multi-level inheritance hops in `parseWeatherAudioConfig()` for symmetry with the first inheritance hop.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 7 regression assertions covering `OpticsState` `cl_scopeindex` / `setbinoc` / `setscope` leading `'+'` sign, bare sign, `yes`/`no`, `INT32` overflow rejection, and multi-level `parseWeatherAudioConfig()` parent inheritance.
- **Verification**:
  - Build `2743` / `2745`: Release x64 succeeded cleanly; full CTest `2744` / `2746` caught SSS fixture syntax issues in the new test (`object Name:Parent { set ... }`).
  - Build `2747`: Release x64 succeeded cleanly (`Exit=0`, `6.09s`).
  - Full CTest `2748`: `82/82` passed (`100%`, `21.39 sec`, `Exit=0`).

## Turn 177 — Float/Bool Parser Symmetry Across audio_bus, sound_runtime, and hud_runtime
- **Changed**:
  - `Native/audio/sound_runtime.cpp`:
    - Added shared `trimAscii()` helper and reused it across `parseDoubleToken`, `parseIntToken`, `parseUnsignedToken`, `parseFloatToken`, and `parseBoolToken`.
    - Updated `parseFloatToken()` to parse directly via `std::strtof` instead of delegating to `parseDoubleToken`, so float underflow (`ERANGE`, e.g. `1e-50`) is rejected consistently with `hud_runtime.cpp`, `audio_bus.cpp`, and `script_audio.cpp`.
    - Updated `parseBoolToken()` to accept `yes` and `no` in addition to `1/on/true` and `0/off/false`, matching `hud_runtime.cpp` and `hud_optics.cpp`.
  - `Native/audio/audio_bus.cpp`:
    - Added `trimAscii()` and updated `parseFloatToken()` to take `std::string_view` and trim leading/trailing ASCII whitespace before checking empty, hex prefix, `std::strtof`, `errno`, end pointer, and `std::isfinite`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 8 regression assertions covering `ERANGE` float underflow (`1e-50`), signed hex prefix (`+0x1`), leading `'+'` float, and `yes`/`no` boolean parsing across `AudioBusController`, `SoundRuntime`, and `HudRuntime`.
- **Verification**:
  - Build `2749`: caught `nearEq`/`SoundRuntime` default-ctor typos in the new test (`Exit=1`); `audio_bus.cpp` and `sound_runtime.cpp` compiled cleanly.
  - Build `2750`: Release x64 succeeded cleanly (`Exit=0`, `6.23s`).
  - Full CTest `2751`: `82/82` passed (`100%`, `21.59 sec`, `Exit=0`).

## Turn 178 — `parseLayoutCommand` Whitespace Symmetry & Integer/Callbox Parser Audit
- **Changed**:
  - `Native/hud/hud_screens.cpp`:
    - Added `<cctype>` and updated `parseLayoutCommand()` to split tokens with `std::isspace(static_cast<unsigned char>(c))` instead of only `' '` and `'\t'`, aligning vertical-tab (`\v`) and form-feed (`\f`) handling with `hud_callbox.cpp`, `hud_runtime.cpp`, and `sound_runtime.cpp`.
  - Audited `Native/audio/sound_runtime.cpp` (`parseIntToken` / `parseUnsignedToken`) and `Native/hud/hud_callbox.cpp` (`CallBoxState::executeCommand`); confirmed sign, overflow, embedded-NUL, and arity handling are already consistent.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 13 regression assertions covering `SoundRuntime` `sound format` / `sound error` unsigned/signed integer sign, hex-prefix, and overflow checks, `parseLayoutCommand` `\v`/`\f` whitespace and `\r` rejection, and `CallBoxState::executeCommand` `\v`/`\f` whitespace with `yes`/`no` and excess-token rejection.
- **Verification**:
  - Build `2752`: Release x64 succeeded cleanly (`Exit=0`, `6.98s`).
  - Full CTest `2753`: `82/82` passed (`100%`, `21.28 sec`, `Exit=0`).

## Turn 179 — Extreme Float Overflow Hardening & ctype Safety Audit
- **Changed**:
  - Audited `std::tolower` / `std::isspace` / `std::isdigit` across `Native/audio/*` and `Native/hud/*`: confirmed all calls already use `unsigned char`.
  - `Native/audio/audio_mixer.cpp`:
    - Replaced `std::sqrt(dx * dx + dy * dy + dz * dz)` and `std::sqrt(rx * rx + ry * ry + rz * rz)` in `computeSpatialGains()` with `std::hypot(...)` so extreme finite coordinates (e.g. `1e25f`) do not overflow.
    - Normalized both direction and `listener.right` components before multiplying in the stereo pan dot product (`(dx * invDist) * (rx * invRightLen) + ...`) so intermediate products cannot overflow to `inf` and produce `NaN`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 5 regression assertions covering `computeSpatialGains()` with `1e25f` coordinates/right vector and `NaN` position, `projectRadarBlip()` at `1e25f`, `BitmapFontMetrics::measureTextWidth()` float overflow guard (`1e38f`), and `computeHudLayout()` with `NaN`/`Inf` config and snapshot fields.
- **Verification**:
  - Build `2754`: Release x64 succeeded cleanly (`Exit=0`, `7.62s`).
  - Full CTest `2755`: `81/82` passed; caught intermediate `dx * rx` dot-product overflow in `computeSpatialGains()` (`audio_hud_synthetic`).
  - Build `2756`: Release x64 succeeded cleanly (`Exit=0`, `2.51s`).
  - Full CTest `2757`: `82/82` passed (`100%`, `20.96 sec`, `Exit=0`).

## Turn 180 — Extreme-Float Audit of `computeDinoSoundMillibels` & `SoftwareAudioMixer::mixFloat`
- **Changed**:
  - `Native/audio/audio_mixer.cpp`:
    - Updated `computeDinoSoundMillibels()` to compute `maxDistance - minDistance` and `distance - minDistance` in `double` intermediates so extreme finite float bounds (e.g. `-1e38f`, `1e38f`) cannot overflow to `inf / inf = NaN` before the `static_cast<std::int32_t>` conversion.
    - Added `!std::isfinite(range) || range <= 0.0 || !std::isfinite(num)` and `!std::isfinite(factor)` guards.
  - Audited `SoftwareAudioMixer::mixFloat()`, `linearToMillibels()`, `millibelsToLinear()`, and `weather_audio.cpp` `static_cast<std::int32_t>` sites: confirmed all other casts and fade/RMS/clamping paths are safe under extreme finite and non-finite inputs.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 5 regression assertions covering `computeDinoSoundMillibels(0.0f, -1e38f, 1e38f) == -2500`, `computeDinoSoundMillibels(1e38f, -1e38f, 1e38f) == -5000`, and `SoftwareAudioMixer::mixFloat()` with extreme spatial params (`1e30f` position/gain, `3e38f` maxDistance, `1e38f` rolloff) and subnormal fade duration (`1e-308`).
- **Verification**:
  - Build `2760`: Release x64 succeeded cleanly (`Exit=0`, `7.54s`).
  - Full CTest `2761`: `82/82` passed (`100%`, `21.12 sec`, `Exit=0`).


## Turn 181 — Extreme-Float & Integer-Overflow Audit of `audio_bus.cpp` & `sound_runtime.cpp`
- **Changed**:
  - `Native/audio/audio_bus.cpp`:
    - Updated `AudioBusController::updateDuck()` to compute the ramp step in `double` instead of `static_cast<float>(dtSec)`, eliminating out-of-range `double`-to-`float` cast UB when `dtSec > FLT_MAX` (e.g. `1e308`).
    - Added `!std::isfinite(rampSec)` guard and clamped `delta` to `1.0` before casting back to `float`.
  - `Native/audio/sound_runtime.cpp`:
    - Replaced `(totalBytes + 1023u) / 1024u` in `SoundRuntime::formatSoundBankStatus()` with overflow-free `(totalBytes / 1024u) + ((totalBytes % 1024u) != 0u ? 1u : 0u)`.
    - Audited `parseUnsignedToken`, `parseFloatToken`, `parseDoubleToken`, `parseIntToken`, and `formatSpatialProbe`: confirmed all remaining integer and float paths are safe.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 3 regression assertions verifying `AudioBusController::updateDuck(1e308)` snaps cleanly on attack and release and interpolates linearly at normal `dtSec`.
- **Verification**:
  - Build `2762`: Release x64 succeeded cleanly (`Exit=0`, `9.57s`).
  - Full CTest `2763`: `82/82` passed (`100%`, `20.77 sec`, `Exit=0`).

## Turn 182 — Extreme-Float Audit of `hud_layout.hpp`, `hud_layout.cpp`, and `hud_screens.cpp`
- **Changed**:
  - `Native/hud/hud_layout.hpp`:
    - Added `<cmath>` and `<limits>`, and hardened `mpsToMph()` / `mphToMps()` to reject non-finite inputs (returning `0.0f`) and clamp out-of-range `double`-to-`float` results to `[-FLT_MAX, FLT_MAX]`.
  - `Native/hud/hud_layout.cpp`:
    - Capped `spread` in `computeReticleLayout()` to `1.0e18f` so `size` and `ringSize` never overflow to `inf`.
    - Updated `projectRadarBlip()` to compute `dx`, `dz`, `std::hypot`, `std::atan2` bearing, and `normDist` in `double` so opposite extreme floats (e.g. `3e38f` vs `-3e38f`) do not overflow before clamping.
    - Updated `layoutNumericDigits()` to advance `curX` in `double` and clamp the cast `drawX` to `[-FLT_MAX, FLT_MAX]`.
    - Updated `HudSpriteCatalog::deriveDigitFontMetrics()` to scale glyph metrics and `lineSpacing` in `double` with clamping to `FLT_MAX`.
  - Audited `Native/hud/hud_screens.cpp`: confirmed `formatElapsedMmSs`, `wrapHudText`, and `buildGameInfoPanel` already guard against non-finite and extreme-float dimensions/spacing.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added 5 regression assertions covering `mpsToMph`/`mphToMps`, `computeReticleLayout`, `projectRadarBlip`, `layoutNumericDigits`, and `deriveDigitFontMetrics` under `FLT_MAX` / opposite extreme floats / `NaN`.
- **Verification**:
  - Build `2764`: Release x64 succeeded cleanly (`Exit=0`, `17.31s`).
  - Full CTest `2765`: `82/82` passed (`100%`, `21.33 sec`, `Exit=0`).

## Turn 183 — Extreme-Float Audit of `hud_font.cpp`, `hud_optics.cpp`, and `hud_callbox.cpp`
- **Changed**:
  - `Native/hud/hud_font.cpp`:
    - Added `clampToFloat()` and `clampToNonNegFloat()` helpers.
    - Updated `lineHeight()`, `measureTextWidth()`, `wrapLines()`, `layoutTextBox()`, `layoutSpriteTextBox()`, and `populateDigitsFromCatalog()` to accumulate and scale in `double` and clamp output positions/dimensions to `[-FLT_MAX, FLT_MAX]` / `[0, FLT_MAX]`.
  - `Native/hud/hud_optics.cpp`:
    - Added `clampToFloat()` helper.
    - Updated `tickEquipTimers()` to compute `timer + dt` in `double` and saturate at `kEquipTimerSaturated` / `-kEquipTimerSaturated` instead of overflowing to `inf`.
    - Updated `OpticsState::buildOverlayLayout()` to compute `tx`, `ty`, and `lineStep` in `double` and clamp emitted text coordinates to `[-FLT_MAX, FLT_MAX]`.
  - `Native/hud/hud_callbox.cpp`:
    - Added `clampToFloat()` and `clampToNonNegFloat()` helpers.
    - Updated `CallBoxState::update()` to guard `elapsedCallSec_ + dtSec` against overflow to `inf` (clamping to `DBL_MAX`).
    - Updated `CallBoxState::buildLayout()` to compute text/bar positions and progress width in `double` with clamping to `[-FLT_MAX, FLT_MAX]` / `[0, FLT_MAX]`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `BitmapFontAtlas::lineHeight` / `measureTextWidth` / `layoutTextBox` / `populateDigitsFromCatalog`, `tickEquipTimers`, `OpticsState::buildOverlayLayout`, `CallBoxState::update(DBL_MAX)`, and `CallBoxState::buildLayout` under `FLT_MAX` inputs.
- **Verification**:
  - Build `2766`: Release x64 succeeded cleanly (`Exit=0`, `9.29s`).
  - Full CTest `2767`: `82/82` passed (`100%`, `20.94 sec`, `Exit=0`).

## Turn 184 — Extreme-Float Audit of `script_audio.cpp`, `weather_audio.cpp`, and `sound_scene.cpp`
- **Changed**:
  - `Native/audio/script_audio.cpp`:
    - Added `<limits>` and guarded `fieldAsFloat()` against out-of-range `double`-to-`float` cast UB (rejecting non-finite values or `|d| > FLT_MAX`).
    - Trimmed ASCII whitespace in `splitObjectName()` to match `parseWeatherAudioConfig()` in `weather_audio.cpp`.
  - `Native/audio/weather_audio.cpp`:
    - Updated `computeWeatherLoopMillibels()` to compute the normalized element fraction and millibel interpolation in `double` for accuracy at large `maxElements` (e.g. `INT32_MAX`).
  - `Native/audio/sound_scene.cpp`:
    - Updated `sanitizeSpatialParams()` fallback distance calculation (`minDistance + 1.0`) to use `double` clamped to `FLT_MAX`, avoiding float precision loss/overflow near `FLT_MAX`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `parseDinoAudio()` out-of-range double delay rejection, `computeWeatherLoopMillibels()` with `INT32_MAX` `maxElements` and `FLT_MAX` count, and `ScheduledSoundQueue::schedule()` `sanitizeSpatialParams()` under `FLT_MAX` `minDistance`.
- **Verification**:
  - Build `2771`: Release x64 succeeded cleanly (`Exit=0`, `7.16s`).
  - Full CTest `2772`: `82/82` passed (`100%`, `20.80 sec`, `Exit=0`).

## Turn 185 — Extreme-Float Audit of `audio_hud_session.cpp`, `hud_audio_bridge.cpp`, and `hud_runtime.cpp`
- **Changed**:
  - `Native/audio/audio_hud_session.cpp`:
    - Added `<limits>` and computed `playerHurtFlashRemainingSec_` and `playerStunTimerSec_` decrements in `double` to avoid `double`-to-`float` cast UB when `dtSec > FLT_MAX`.
    - Guarded the stasis mine beep `dtSec` cast with `dtSec <= FLT_MAX` (avoiding UB while preserving the existing contract and `1.1f` precision).
  - `Native/audio/hud_audio_bridge.cpp`:
    - Added `<limits>` and clamped `computePlayerAttachmentPose()` world position and rotation arithmetic in `double` to `[-FLT_MAX, FLT_MAX]` (converting non-finite results to `0.0f`) to avoid `double`-to-`float` cast UB and overflow.
  - `Native/hud/hud_runtime.cpp`:
    - Audited and confirmed clean (`parseFloatToken`, `HudRuntime::update`, `formatStatus`, `formatCvars`, `formatAnchors`, `formatFonts`, and `formatEquipment` already guard non-finite values and overflow).
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `computePlayerAttachmentPose()` under `FLT_MAX` inputs and `AudioHudSession::step()` with `dtSec = 1e300` (clears hurt flash, stun timer, and item-used dialog while keeping the stasis mine beep suppressed per contract).
- **Verification**:
  - Build `2776`: Release x64 succeeded cleanly (`Exit=0`, `7.99s`).
  - Full CTest `2777`: `82/82` passed (`100%`, `21.67 sec`, `Exit=0`).

## Turn 186 — Extreme-Float and Integer-Overflow Audit of `wasapi_backend.cpp`, `audio_mixer.cpp`, and `hud_screens.cpp`
- **Changed**:
  - `Native/hud/hud_screens.cpp`:
    - Added `<limits>` and `clampToFloat(double)` helper (returns `0.0f` for non-finite values, clamps to `[-FLT_MAX, FLT_MAX]`).
    - Computed `computeTsuKeyLegend()` height, row Y, icon Y, and text positions in `double` clamped via `clampToFloat` so extreme finite float inputs (`FLT_MAX`) cannot overflow to `inf`.
  - `Native/audio/audio_mixer.cpp`:
    - In `SoftwareAudioMixer::mixFloat()`, compared `v.frameCursor >= static_cast<double>(srcLen)` before casting to `std::size_t` to avoid float-to-integer conversion UB for out-of-range finite cursors.
  - `Native/audio/wasapi_backend.cpp`:
    - In `WasapiAudioBackend::renderLoop()`, widened frame/channel buffer index arithmetic to `std::size_t` for both float32 and PCM16 mix loops.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `computeTsuKeyLegend()` stays finite under `FLT_MAX` inputs.
- **Verification**:
  - Build `2778`: Release x64 succeeded cleanly (`Exit=0`, `17.78s`).
  - Full CTest `2779`: `82/82` passed (`100%`, `32.40 sec`, `Exit=0`).

## Turn 187 — Extreme-Float Overflow Hardening in `hud_layout.cpp`
- **Changed**:
  - `Native/hud/hud_layout.cpp`:
    - Added `clampToFloat(double)` helper (returns `0.0f` for non-finite values, clamps to `[-FLT_MAX, FLT_MAX]`).
    - Hardened `computeHudScreenAnchors()` to compute anchor dimensions and positions in `double` clamped via `clampToFloat()` so extreme finite inputs (`FLT_MAX` viewport or margin) cannot overflow to `±inf`.
    - Hardened `computeRadarDiscLayout()` to compute disc bounds, player blip position, and projected blip positions in `double` clamped via `clampToFloat()`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `computeHudScreenAnchors()` and `computeRadarDiscLayout()` stay finite under `FLT_MAX` inputs.
- **Verification**:
  - Build `2781`: Release x64 succeeded cleanly (`Exit=0`, `7.53s`). (Build `2780` caught a duplicate local variable name `extAnchors`, renamed to `extScreenAnchors`.)
  - Full CTest `2782`: `82/82` passed (`100%`, `21.25 sec`, `Exit=0`).

## Turn 188 — Extreme-Float Overflow Hardening in `HudRect` and `computeHudLayout`
- **Changed**:
  - `Native/hud/hud_layout.hpp`:
    - Included `<algorithm>` and hardened `HudRect::centerX()`, `centerY()`, `right()`, and `bottom()` to compute in `double` clamped via `clampToFloat()` to `[-FLT_MAX, FLT_MAX]` (returning `0.0f` for non-finite inputs).
  - `Native/hud/hud_layout.cpp`:
    - Hardened `computeHudLayout()` crosshair bar segment positioning, ammo text placement, equipment slot vertical stacking (`double eqY`), callbox text, mission timer text, binocular target/range text, and area limitations text to compute in `double` clamped via `clampToFloat()`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `HudRect` accessors and `computeHudLayout()` stay finite under `FLT_MAX` viewport and font metrics.
- **Verification**:
  - Build `2783`: Release x64 succeeded cleanly (`Exit=0`, `17.27s`).
  - Full CTest `2784`: `82/82` passed (`100%`, `20.90 sec`, `Exit=0`).

## Turn 189 — Direct Integer Millibel Path in `SoundRuntime::formatSpatialProbe`
- **Changed**:
  - `Native/audio/sound_runtime.cpp`:
    - Removed unnecessary `int32_t -> float -> int` round-trip in `SoundRuntime::formatSpatialProbe()` so `linearToMillibels(gains.attenuation)` (already clamped to `[kMinMillibels, kMaxMillibels]`) is cast directly to `int`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added `sound probe` regression assertions verifying `dist=0` reports `atten=1.000` / `mB=0` and `dist=3.4e38` clamps cleanly to `atten=0.000` / `mB=-10000` / `inMaxDist=0`.
- **Verification**:
  - Build `2785`: Release x64 succeeded cleanly (`Exit=0`, `10.11s`).
  - Full CTest `2786`: `82/82` passed (`100%`, `20.84 sec`, `Exit=0`).

## Turn 190 — Extreme-Float Hardening in `computeSpatialGains` & Placeholder Audit
- **Changed**:
  - `Native/audio/audio_mixer.cpp`:
    - Hardened `computeSpatialGains()` to compute listener-to-source deltas (`dx`, `dy`, `dz`), `std::hypot` distance, default attenuation (`overMin`, `denom`, `inv`, `window`), and stereo pan (`rightLen`, `dot`) in `double` intermediates, clamping finite distance to `FLT_MAX` so opposite extreme positions (`-FLT_MAX` vs `+FLT_MAX`) and large `listener.right` vectors (`{FLT_MAX, FLT_MAX, 0}`) do not overflow in `float`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added `computeSpatialGains` regression assertions verifying finite clamped distance (`FLT_MAX`), attenuation (`0.0f`), and stereo pan (`~0.707f`) under opposite `FLT_MAX` positions and `listener.right = {FLT_MAX, FLT_MAX, 0}`.
  - Audited remaining `// PLACEHOLDER` markers across `Native/audio/*` and `Native/hud/*` (63 lines across 18 files):
    - Most remaining markers are layout pixel sizes / font metrics (`hud_layout.*`: 21, `hud_font.*`: 11, `hud_screens.*`: 5, `hud_optics.*`: 6), headless software-mixer HW cap stubs (`sound_runtime.*`: 7), or default tuning constants (`audio_bus.hpp`: 4, `audio_mixer.*`: 4, `hud_callbox.hpp`: 1, `hud_runtime.hpp`: 1, `hud_audio_bridge.hpp`: 1, `audio_hud_session.hpp`: 1, `sound_scene.cpp`: 1).
    - `SDEBinoc` constants (`10240.0f` @ `0x005C19C8`, `0.85f` @ `0x005C1A20`, `0.7` @ `0x005C1A28`, `2.0` @ `0x005C1A30`) are already wired in `Native/hud/hud_optics.hpp`.
    - Remaining HUD font (`f_16`/`f_11`) and `screens.scr` anchor offsets require original runtime assets not present in `verify-1215`.
- **Verification**:
  - Build `2787`: Release x64 succeeded cleanly (`Exit=0`, `9.69s`).
  - Full CTest `2788`: `82/82` passed (`100%`, `20.54 sec`, `Exit=0`).

## Turn 191 — Harden Angle Normalization and Bearing Projection Against Float Overflow
- **Changed**:
  - `Native/hud/hud_layout.cpp`:
    - Clamped `normalizeAngleDeg()` so tiny negative floats (e.g. `-1e-8f`) that round up to `360.0f` after `a += 360.0f` wrap cleanly to `0.0f`, guaranteeing `[0.0f, 360.0f)`.
    - Hardened `computeRelativeBearingDegrees()` to reject non-finite inputs and normalize both `targetBearingDeg` and `viewerYawDeg` before subtracting, preventing overflow to `+Inf` when opposite extreme floats (`FLT_MAX` vs `-FLT_MAX`) are passed.
    - Hardened `projectRadarBlip()` to compute `halfFov` and `compassStripU` in `double` so `compassFovDeg = FLT_MAX` stays finite and clamped to `[0.0f, 1.0f]`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `normalizeAngleDeg(-1e-8f) == 0.0f`, `computeRelativeBearingDegrees` wrap-around and `FLT_MAX` / `-FLT_MAX` / `NaN` inputs, and `projectRadarBlip` under `compassFovDeg = FLT_MAX`.
- **Verification**:
  - Build `2789`: Release x64 succeeded cleanly (`Exit=0`, `8.76s`).
  - Full CTest `2790`: `82/82` passed (`100%`, `21.12 sec`, `Exit=0`).

## Turn 192 — Harden `computeReticleLayout` and `BitmapFontMetrics::measureTextWidth` Against Float Overflow
- **Changed**:
  - `Native/hud/hud_layout.cpp`:
    - Hardened `computeReticleLayout()` to compute `safeW`, `safeH`, `cx`, `cy`, `spread`, `size`, and `ringSize` in `double` and clamp emitted `HudRect` positions/sizes via `clampToFloat()` so extreme `viewportW`/`viewportH` (`FLT_MAX`) or `spreadPixels` cannot produce `±Inf`.
    - Hardened `BitmapFontMetrics::measureTextWidth()` to compute intermediates in `double` while preserving the existing `0.0f` overflow-guard contract when the result is non-finite or exceeds `FLT_MAX`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `BitmapFontMetrics::measureTextWidth()` under `FLT_MAX` / `scale = 2.0f` / `NaN` inputs and `computeReticleLayout()` under `FLT_MAX` viewport and `spreadPixels` (`Indicator` mode).
- **Verification**:
  - Build `2794`: Release x64 succeeded cleanly (`Exit=0`, `9.14s`). (Build `2791` caught a duplicate local variable name `reticleFinite`, renamed to `extReticleFinite`; build `2792` succeeded; CTest `2793` caught the existing `measureTextWidth` `0.0f` overflow-guard test, preserved.)
  - Full CTest `2795`: `82/82` passed (`100%`, `21.36 sec`, `Exit=0`).

## Turn 193 — Enlarge `hud_wind` and `hud_binoc_range` Format Buffers Against Truncation
- **Changed**:
  - `Native/hud/hud_layout.cpp`:
    - Enlarged `hud_wind` `std::snprintf` buffer from `char buf[64]` to `char buf[128]` so extreme finite `windSpeedMps` (e.g. `FLT_MAX`, ~104 formatted chars) never truncates mid-string.
    - Enlarged `hud_binoc_range` `std::snprintf` buffer from `char rbuf[96]` to `char rbuf[128]` for safe headroom under extreme finite `distanceMeters` and `zoomFactor`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `hud_wind` and `hud_binoc_range` do not truncate or produce `inf` when given `FLT_MAX` wind speed, distance, and zoom inputs.
- **Verification**:
  - Build `2796`: Release x64 succeeded cleanly (`Exit=0`, `9.85s`).
  - Full CTest `2797`: `82/82` passed (`100%`, `21.15 sec`, `Exit=0`).

## Turn 194 — Eliminate `hud_ammo_text` Truncation and Harden Compass/Radar Layout
- **Changed**:
  - `Native/hud/hud_layout.cpp`:
    - Replaced the fixed `char buf[96]` `std::snprintf` buffer in `hud_ammo_text` with direct `std::string` construction so long `snapshot.weapon.name` values never truncate ammo counts or reload percentages.
    - Hardened `hud_compass_strip`, `compass_blip_*`, and `RadarDiscConfig` geometry inside `computeHudLayout()` to compute intermediates in `double` and clamp via `clampToFloat()` so extreme `viewportWidth`/`viewportHeight` (`FLT_MAX`) cannot overflow to `±Inf`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `hud_ammo_text` does not truncate a 130-character weapon name in either ammo (`7/42`) or reload (`RELOAD 75%`) mode.
    - Added regression assertions verifying `hud_compass_strip` and `radar_disc_bg` stay finite under a `FLT_MAX` viewport.
- **Verification**:
  - Build `2798`: Release x64 succeeded cleanly (`Exit=0`, `9.72s`).
  - Full CTest `2799`: `82/82` passed (`100%`, `20.10 sec`, `Exit=0`).

## Turn 195 — Reset Reused Voice Slots and Harden `buildGameInfoPanel` Layout
- **Changed**:
  - `Native/audio/audio_mixer.cpp`:
    - Reset `v = Voice{};` inside `SoftwareAudioMixer::play()` before populating a claimed voice slot so reused slots can never retain stale fade, pause, or priority state.
  - `Native/hud/hud_screens.cpp`:
    - Hardened `buildGameInfoPanel()` to compute `panelW`, `panelH`, `panel.bounds`, `cursorY`, `textMaxW`, `maxBodyY`, and `stats`/`footer` Y positions in `double` and clamp via `clampToFloat()` so extreme `viewportW`/`viewportH` or `font.lineSpacing` (`FLT_MAX`) inputs stay finite.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `buildGameInfoPanel()` stays finite under `FLT_MAX` viewport and `lineSpacing` (with `showStats`, `bodyLines`, and `footerHint`).
    - Added regression assertions verifying `SoftwareAudioMixer::play()` cleanly resets fade and pause state on a reused voice slot.
- **Verification**:
  - Build `2800`: Release x64 succeeded cleanly (`Exit=0`, `10.35s`).
  - Full CTest `2801`: `82/82` passed (`100%`, `21.38 sec`, `Exit=0`).

## Turn 196 — Advance Voices and Fades Under Zero `masterGain`
- **Changed**:
  - `Native/audio/audio_mixer.cpp`:
    - Replaced the early return in `SoftwareAudioMixer::mixFloat()` when `masterGain_ <= 0.0f && !muted_` with `const bool silent = muted_ || (masterGain_ <= 0.0f);` so voices keep advancing cursors, stepping fades, and retiring finished one-shots at zero master gain identically to muted playback while still outputting exact silence and zero RMS.
    - Cleared `v.fadeStopAtEnd = false;` when a non-stopping fade finishes inside `mixFloat()`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying that `masterGain == 0.0f` outputs silence with zero RMS while retiring finished one-shot voices, retiring stop-at-end faded voices, and completing non-stopping fades at `targetGain`.
- **Verification**:
  - Build `2804`: Release x64 succeeded cleanly (`Exit=0`, `8.68s`).
  - Full CTest `2805`: `82/82` passed (`100%`, `20.95 sec`, `Exit=0`).

## Turn 197 — Cancel Active Fade on `updateVoiceParams` and Preserve Newlines in `wrapHudText`
- **Changed**:
  - `Native/audio/audio_mixer.cpp`:
    - Cleared `v.fadeActive = false;` and `v.fadeStopAtEnd = false;` in `SoftwareAudioMixer::updateVoiceParams()` (matching `setVoiceGain` and `setStemGain`) so explicit `baseGain` updates from callers like weather/weapon/callbox loops are not overwritten or stopped by a stale active fade.
  - `Native/hud/hud_screens.cpp`:
    - Updated `wrapHudText()` to split on explicit LF/CRLF/CR line breaks before word-wrapping each segment, preserving explicit newlines and blank lines in dialog body text instead of collapsing them via `std::istringstream` extraction.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions verifying `updateVoiceParams()` cancels an active stop-fade and retains the updated `baseGain` across `mixFloat()`.
    - Added regression assertions verifying `wrapHudText()` preserves explicit LF, blank, and CRLF line breaks.
- **Verification**:
  - Build `2806`: Release x64 succeeded cleanly (`Exit=0`, `10.97s`).
  - Full CTest `2807`: `82/82` passed (`100%`, `21.35 sec`, `Exit=0`).

## Turn 198 — Preserve Whitespace-Only Lines in `wrapLines`, Short-Circuit `buildGameInfoPanel`, and Clamp `callbox_phase` Y
- **Changed**:
  - `Native/hud/hud_font.cpp`:
    - Tracked `emittedForSegment` in `BitmapFontAtlas::wrapLines()` so whitespace-only lines emit a blank line (matching empty-line handling) instead of being silently dropped when word-wrapping is enabled.
  - `Native/hud/hud_screens.cpp`:
    - Added an outer-loop `cursorY + lineSpacing > maxBodyY` check in `buildGameInfoPanel()` so it stops calling `wrapHudText()` on remaining paragraphs once the panel body height is full.
  - `Native/hud/hud_callbox.cpp`:
    - Clamped `callbox_phase` text Y position to `>= r.y + padY` in `CallBoxState::buildLayout()` so short anchor rectangles cannot push the status label above the panel header padding.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `BitmapFontAtlas::wrapLines()` whitespace-only lines, `buildGameInfoPanel()` body truncation, and `CallBoxState::buildLayout()` short-rect `callbox_phase` Y clamping.
- **Verification**:
  - Build `2808`: Release x64 succeeded cleanly (`Exit=0`, `10.7s`).
  - Full CTest `2809`: `82/82` passed (`100%`, `21.46 sec`, `Exit=0`).

## Turn 199 — Fix `updateDuck` Ramp at `duckLevel=1.0` and Restore CallBox Targets in `HudRuntime::reset`
- **Changed**:
  - `Native/audio/audio_bus.cpp`:
    - Updated `AudioBusController::updateDuck()` to use `span = (duckLevel_ < 1.0f) ? (1.0 - duckLevel_) : 1.0` so raising `duckLevel_` to `1.0f` while `currentDuckGain_ < 1.0f` ramps smoothly over `duckReleaseSec_` instead of snapping immediately to `1.0f`.
  - `Native/hud/hud_runtime.hpp`, `Native/hud/hud_runtime.cpp`, `Native/audio/audio_hud_session.hpp`, `Native/audio/audio_hud_session.cpp`:
    - Restored `callBox_.setTargets(makeDefaultCallBoxTargets())` inside `HudRuntime::reset()` (matching the constructor) so `callbox on`/`use` remain usable after reset; removed `noexcept` on `HudRuntime::reset()` and `AudioHudSession::reset()` accordingly.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added regression assertions covering `AudioBusController::updateDuck()` ramping when `duckLevel_` is raised to `1.0f` and `HudRuntime::reset()` restoring default callbox targets.
- **Verification**:
  - Build `2811`: Release x64 succeeded cleanly (`Exit=0`, `9.01s`). (Build `2810` failed due to unqualified `HudRuntime` in `testNonFiniteAndParseHardening()`, fixed before `2811`.)
  - Full CTest `2812`: `82/82` passed (`100%`, `21.24 sec`, `Exit=0`).

## Turn 200 — Unified `PreyAudioHud` Library, Live `FieldRuntime` Audio/HUD Bridge, and D3D11/2D Overlay Adapter
- **Changed**:
  - `Native/CMakeLists.txt`:
    - Added unified static library target `PreyAudioHud` compiling all `Native/audio/*.cpp` and `Native/hud/*.cpp` with optional `PREY_AUDIO_ENABLE_WASAPI` (`PP_AUDIO_ENABLE_WASAPI=1`, `ole32`, `uuid`) on Win32, ready to link into the main playable executable.
    - Updated `PreyAudioHudTests` to link `PreyAudioHud` directly instead of duplicating source lists.
  - `Native/hud/hud_d3d11_overlay.hpp`, `Native/hud/hud_d3d11_overlay.cpp`:
    - Added portable NDC screen-space overlay draw-list builder (`HudOverlayQuad`, `HudOverlayDrawList`, `buildHudOverlayDrawList`) covering reticle, ammo counter, compass, radar/TSU blips, optics (scope/binoculars), callbox, hurt/blood flash, night-vision tint, and HUD text boxes, sorted by layer.
    - Added optional Win64 D3D11 adapter (`HudD3D11Overlay`, gated behind `PP_HUD_ENABLE_D3D11`) submitting batches through `D3D11Renderer` with a cached 1x1 white SRV.
  - `Native/audio/live_audio_hud_integration.hpp`, `Native/audio/live_audio_hud_integration.cpp`:
    - Added `LiveAudioHudIntegration` owning an optional `WasapiAudioBackend` (falling back cleanly to `SoftwareAudioMixer`) or using an external `IAudioBackend&`.
    - Implemented `buildHudSnapshotFromFieldTick`, `buildListenerFromZoneWalk`, and `updateFromFieldTick` consuming live `FieldTickResult` + `FieldActorSyncState` frames: updates 3D listener pose, dispatches weapon fire/reload/dry-fire, spatial dino vocal/footstep, and player hurt/death cues, advances `AudioHudSession`, and emits `HudOverlayDrawList`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added `testLiveAudioHudIntegration()` covering 3D listener updates, radar blips, weapon/dino/footstep cue dispatch with non-zero stereo PCM mixing, optics/callbox/night-vision/hurt-flash overlay quads, layer ordering, stats tracking, reset, and degenerate viewport handling.
    - Added `#undef near` after Windows-pulling headers to prevent `minwindef.h` macro collision.
- **Verification**:
  - Configure `2820`: Release x64 succeeded cleanly (`Exit=0`, `1.3s`).
  - Build `2824`: Release x64 succeeded cleanly (`Exit=0`, `11.05s`).
  - Full CTest `2825` (no filter, 88 tests): `88/88` passed (`100%`, `23.31 sec`, `Exit=0`).

## Turn 201 — Real Win64 D3D11 HUD Overlay Adapter, STX SRV Cache, and WARP Offscreen Verification
- **Changed**:
  - `Native/hud/hud_d3d11_overlay.hpp`, `Native/hud/hud_d3d11_overlay.cpp`:
    - Fixed `HudD3D11Overlay::draw()` to match the real `pp::DrawBatch`, `pp::SceneVertex`, and `pp::d3d11::D3D11Renderer::submitBatch(target, batch, textureSrv, blendMode)` API (previously masked when `PP_HUD_ENABLE_D3D11` was unset).
    - Added cached textured STX sprite SRV support (`registerStexTexture`, `registerTexturePlan`, `loadStexDirectory`, `clearTextureCache`, `hasTexture`, `loadedTextureCount`) using `pp::Reader` + `pp::StexTexture` + `pp::tryBuildTextureUploadPlan` + `pp::d3d11::createTexture2DSrv` keyed by `HudSpriteCatalog::normalizeStxStem`.
    - Updated `draw()` to route quads to cached STX SRVs (falling back to the 1x1 white SRV), flush on SRV or `BlendMode` transitions, and track `lastSubmittedQuadCount`, `lastTexturedQuadCount`, and `lastDrawCallCount`.
  - `Native/CMakeLists.txt`:
    - Added `option(PREY_HUD_ENABLE_D3D11 "Enable Win64 D3D11 HUD overlay adapter" ON)` on Win64 when `TARGET PreyRendererD3D11`, defining `PP_HUD_ENABLE_D3D11=1` and linking `PreyRendererD3D11` and `d3d11` publicly into `PreyAudioHud`.
  - `Native/tests/audio_hud_tests.cpp`:
    - Added `testHudD3D11OverlayWarp()` under `PP_HUD_ENABLE_D3D11`: creates a WARP D3D11 device/context, initializes `D3D11Renderer` and `HudD3D11Overlay`, uploads a synthetic RGBA8 `TextureUploadPlan` under `"0001-hud_reticle.stx"`, renders a live `LiveAudioHudIntegration::updateFromFieldTick` draw list + textured reticle quad to a 128x128 offscreen RGBA8 RTV, verifies batch flushing and textured SRV routing, reads back rendered pixels to prove non-zero output, and verifies `clearTextureCache()`.
    - Added `#undef far` and `#undef small` next to `#undef near` to avoid Windows header macro collisions in `audio_hud_tests.cpp`.
- **Verification**:
  - Configure `2830`: Release x64 succeeded cleanly (`Exit=0`, `1.05s`).
  - Build `2833`: Release x64 succeeded cleanly (`Exit=0`, `12.59s`, including `PreyAudioHud.lib` with `PP_HUD_ENABLE_D3D11=1` and `PreyAudioHudTests.exe`).
    - Intermediate builds: `2831` (`StexTexture::loadFile` -> `Reader` + `StexTexture`), `2832` (`minwindef.h` `small` macro collision) — both resolved before `2833`.
  - Full CTest `2834` (no filter, 88 tests): `88/88` passed (`100%`, `24.16 sec`, `Exit=0`, including `audio_hud_synthetic` running the WARP D3D11 overlay test in `1.50 sec`).

## Turn 202 — Corpus STX Upload + Live FieldTick WARP Render + WASAPI Endpoint Probe
- **Changed**:
  - `Native/tests/audio_hud_tests.cpp`:
    - Extended `runCorpusTests()` under `PP_HUD_ENABLE_D3D11` with an end-to-end corpus integration test that loads the real WAV/SSS/STX corpus into `LiveAudioHudIntegration`, uploads all corpus STX textures via `HudD3D11Overlay::loadStexDirectory()` on a WARP `ID3D11Device`, runs a live `FieldTickResult` frame (with actor blip, callbox, aiming, hurt flash, night vision, and footstep trigger), draws the resulting overlay to a 256x256 RGBA8 RTV, and verifies non-zero pixel readback and textured SRV routing.
- **Verification**:
  - Build `2850`: Release x64 succeeded cleanly (`Exit=0`, `10.48s`).
  - Full CTest `2851` (no filter, 88 tests): `88/88` passed (`100%`, `23.00 sec`, `Exit=0`, `audio_hud_synthetic` 1.57s, `audio_hud_corpus` 2.01s, `audio_hud_wasapi_smoke` 0.03s).
  - Verbose `audio_hud_corpus` output:
    - `HUD_D3D11_CORPUS uploaded=307 stxErrors=0 quads=24 texturedQuads=18 drawCalls=19 litPixels=65536`
  - Headless WASAPI render endpoint probe (`PreyAudioWasapiSmoke.exe --probe`):
    - `WASAPI_PROBE initialized=1 status=WASAPI shared-mode event-driven render pump running`
    - `AUDIO_HUD_WASAPI_SMOKE passed`

## Implemented (Turn 203)

### 1. Live Ambient & Weather Audio Bridge Wiring (`Native/audio/live_audio_hud_integration.hpp`, `Native/audio/live_audio_hud_integration.cpp`)
- Wired `LiveAudioHudConfig::enableAmbientLoop` directly to `SoundRuntime::setAmbientSoundsEnabled()` in both `LiveAudioHudIntegration` constructors and per-frame in `updateFromFieldTick()`.
- Added `weatherElement`, `weatherIntensity`, and `thunderTrigger` to `LiveAudioHudFrameInputs`, plus `weatherLoopActive` and `thunderPlayed` / `thunderEventsDispatched` reporting in `LiveAudioHudFrameResult` and `LiveAudioHudStats`.
- Drove `SoundRuntime::weather()` (`WeatherAudioController`) per frame when `enableWeatherAudio && enableAmbientLoop` are enabled: starts/updates the active weather bed loop, stops it cleanly when cleared or disabled, and dispatches deterministic thunder one-shots when triggered.

### 2. Integration & Depth-Preservation Tests (`Native/tests/audio_hud_tests.cpp`)
- Extended `testLiveAudioHudIntegration()` to cover live `WeatherElementRain` loop activation, deterministic `thunder01` dispatch, and clean teardown when `weatherElement` is cleared.
- Extended `testHudD3D11OverlayWarp()` to bind a `128x128` `DXGI_FORMAT_D32_FLOAT` DSV cleared to `0.5f` and verify via staging readback that `HudD3D11Overlay::draw()` leaves all scene depth pixels untouched (`alteredDepth == 0`).

## Verification (Turn 203)
- Build `2860` (`Run-AudioHud.ps1 -Action build -Num 2860`): Release x64 succeeded cleanly (`Exit=0`, `13.73s`).
- Full CTest `2861` (no filter, 88 tests): `88/88` passed (`100%`, `21.82 sec`, `Exit=0`, `audio_hud_synthetic` 1.55s).

## Implemented (Turn 204 — Live Loop Viewport Resize & Software Audio Fallback)
- `Native/audio/live_audio_hud_integration.hpp`, `Native/audio/live_audio_hud_integration.cpp`:
  - Added `LiveAudioHudIntegration::setViewportSize(float width, float height)` to keep `config_` and `AudioHudSession::hud().config()` synchronized on window/swapchain resize while ignoring non-finite or non-positive sizes.
  - Added graceful software mixer fallback when `useWasapiIfAvailable` is requested and WASAPI is disabled at compile time or fails `initializeOutput()` at runtime, tracked via `LiveAudioHudStats::usingSoftwareFallback` and `isSoftwareFallbackActive()` (preserved across `reset()`).
  - Passed the already-computed `ListenerState` into `dispatchFieldAudioCues()` instead of recomputing it per cue inside the frame loop.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testLiveAudioHudIntegration()` to verify `setViewportSize(1280, 720)` + invalid size rejection, software fallback activation when WASAPI is disabled/unavailable, live cue dispatch under fallback, and `reset()` preserving `usingSoftwareFallback`.

## Verification (Turn 204)
- Build `2874` (`Run-AudioHud.ps1 -Action build -Num 2874`): Release x64 succeeded cleanly (`Exit=0`, `10.27s`).
- Full CTest `2875` (no filter, 88 tests): `88/88` passed (`100%`, `24.23 sec`, `Exit=0`).

## Implemented (Turn 205 — BackendProxy Fix for Seamless WASAPI Fallback)
- `Native/audio/live_audio_hud_integration.hpp`, `Native/audio/live_audio_hud_integration.cpp`:
  - Fixed a real integration bug where switching `activeBackend_` from `ownedWasapi_` to `ownedSoftware_` on `initializeOutput()` fallback left `AudioHudSession` / `SoundRuntime` holding a reference to the uninitialized `ownedWasapi_` instance.
  - Added internal forwarding `LiveAudioHudIntegration::BackendProxy` (bound once into `AudioHudSession`) and updated `backendProxy_->setTarget(activeBackend_)` whenever `activeBackend_` changes in `initializeOutput()`, so callbox, equipment, pain/death, stasis-mine beep, weather, and `reset()` calls all route seamlessly to the live backend.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended the software-fallback check in `testLiveAudioHudIntegration()` to assert `session().sound().backend().activeVoiceCount() == backend().activeVoiceCount()` both during active fallback cue dispatch and after `reset()`.

## Verification (Turn 205)
- Build `2880` (`Run-AudioHud.ps1 -Action build -Num 2880`): Release x64 succeeded cleanly (`Exit=0`, `15.76s`).
- Full CTest `2881` (no filter, 88 tests): `88/88` passed (`100%`, `23.10 sec`, `Exit=0`, `audio_hud_synthetic` 1.53s).

## Implemented (Turn 206 — `HudD3D11Overlay` RTV & `ProductionD3D11Submitter` Overloads + Target Sanitization)
- `Native/hud/hud_d3d11_overlay.hpp`, `Native/hud/hud_d3d11_overlay.cpp`:
  - Refactored `HudD3D11Overlay::draw` into a private `drawImpl<Submitter>` helper that sanitizes the target (`depthTarget = nullptr`, `boundaryFog = nullptr`, `farClipGuard.enabled = false`) so 2D HUD overlay draws never touch scene depth or inherit scene boundary fog even when passed a live 3D scene pass target.
  - Added swapchain/backbuffer RTV convenience overloads (`ID3D11RenderTargetView*`, `viewportWidth`, `viewportHeight`) rejecting null RTVs and non-positive or non-finite viewport dimensions with `E_INVALIDARG`.
  - Added `d3d11::ProductionD3D11Submitter` overloads (both `OffscreenPassTarget` and RTV convenience overload) so the live executable can draw HUD overlays through either `D3D11Renderer` or `ProductionD3D11Submitter`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify null-RTV and zero-width rejection, `D3D11Renderer` RTV overload, `ProductionD3D11Submitter` target sanitization with a dirty scene target (`depthTarget != nullptr`, `farClipGuard.enabled = true`), and `ProductionD3D11Submitter` RTV overload.

## Verification (Turn 206)
- Build `2882` (`Run-AudioHud.ps1 -Action build -Num 2882`): Release x64 succeeded cleanly (`Exit=0`, `16.36s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2890` (no filter, 88 tests): `88/88` passed (`100%`, `20.63 sec`, `Exit=0`, `audio_hud_synthetic` 2.65s).

## Implemented (Turn 207 — Optional Untextured Text Quad Skipping in `HudD3D11Overlay`)
- `Native/hud/hud_d3d11_overlay.hpp`, `Native/hud/hud_d3d11_overlay.cpp`:
  - Added `setSkipUntexturedTextQuads(bool)` / `skipUntexturedTextQuads()` (default `false` for backward compatibility) and `lastSkippedQuadCount()` on `HudD3D11Overlay`.
  - When enabled, `HudOverlayCategory::HudText` quads without a cached texture SRV are skipped instead of drawn as solid white 1x1 fallback rectangles over the live 3D frame; batch group initialization now defers until the first submitted quad so skipping leading text quads is safe.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify default-off behavior, skipping untextured `HudText` quads when enabled (`lastSubmittedQuadCount() + lastSkippedQuadCount() == drawList.quads.size()`), and returning `S_OK` with zero draw calls when all quads are skipped.

## Verification (Turn 207)
- Build `2901` (`Run-AudioHud.ps1 -Action build -Num 2901`): Release x64 succeeded cleanly (`Exit=0`, `16.35s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2902` (no filter, 88 tests): `88/88` passed (`100%`, `20.75 sec`, `Exit=0`, `audio_hud_synthetic` 2.76s).

## Implemented (Turn 208 — Built-in 5x7 ASCII Bitmap Font Atlas in `HudD3D11Overlay`)
- `Native/hud/hud_d3d11_overlay.hpp`, `Native/hud/hud_d3d11_overlay.cpp`:
  - Added UV sub-rectangle fields (`uvMinX`, `uvMinY`, `uvMaxX`, `uvMaxY`, defaulting to `[0, 1] x [0, 1]`) to `HudOverlayQuad` and updated vertex emission in `HudD3D11Overlay::drawImpl` to use them.
  - Added `createBitmapFontAtlas()` to `HudD3D11Overlay::initialize()`, baking a self-contained 5x7 monochrome ASCII (32..126) font sheet into a 96x48 RGBA8 SRV (16x6 grid of 6x8 cells, white RGB + 0/255 alpha for vertex-color tinting) released cleanly in `shutdown()`.
  - Added `setRenderTextGlyphs(bool)` / `renderTextGlyphs()` (default `false` for backward compatibility), `hasFontAtlas()`, and `lastTextGlyphQuadCount()`. When enabled, untextured quads carrying a non-empty `label` (mission timer, ammo string, wind readout, callbox text) expand into batched textured ASCII glyph quads sampling the built-in font SRV, skipping whitespace and taking precedence over `setSkipUntexturedTextQuads(true)`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify `hasFontAtlas()`, default-off `renderTextGlyphs()`, `"02:05"` rendering as 5 batched textured glyph quads in 1 draw call, `"A B"` skipping whitespace (2 glyph quads, 1 draw call), and full `drawList` rendering with bitmap text glyphs enabled.

## Verification (Turn 208)
- Build `2911` (`Run-AudioHud.ps1 -Action build -Num 2911`): Release x64 succeeded cleanly (`Exit=0`, `17.48s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2912` (no filter, 88 tests): `88/88` passed (`100%`, `23.99 sec`, `Exit=0`, `audio_hud_synthetic` 3.22s).

## Implemented (Turn 209 - Sprite/Text RGBA Normalization, UV Forwarding, and Multi-Line Glyph Wrapping)
- `Native/hud/hud_d3d11_overlay.cpp`:
  - Fixed `buildHudOverlayDrawList()` to normalize `uint8_t` `HudColorRgba` values (`0..255` -> `0.0f..1.0f`) for both `HudSpriteCommand::tint` (full RGBA multiply instead of clamping raw `tint.a` directly to `1.0f` and ignoring RGB) and `HudTextCommand::color`.
  - Forwarded `HudSpriteCommand::uvOffsetU` / `uvWidth` into `HudOverlayQuad::uvMinX` / `uvMaxX` so scrolling compass strips and cropped bar fills sample the intended UV sub-rectangle.
  - Updated `HudD3D11Overlay::drawImpl` bitmap text glyph emission to split multi-line labels on `'\n'` (ignoring `'\r'`), wrapping lines vertically inside the quad bounds (e.g. multi-line callbox prompts) while staying batched in a single draw call.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify multi-line label wrapping (`"AB\r\nCD"` -> 4 batched textured glyph quads, 1 draw call), sprite `uvOffsetU`/`uvWidth` forwarding, sprite `uint8_t` RGBA tint normalization, and text `uint8_t` RGBA color normalization.

## Verification (Turn 209)
- Build `2915` (`Run-AudioHud.ps1 -Action build -Num 2915`): Release x64 succeeded cleanly (`Exit=0`, `14.74s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2916` (no filter, 88 tests): `88/88` passed (`100%`, `22.88 sec`, `Exit=0`, `audio_hud_synthetic` 3.17s).

## Implemented (Turn 210 - Multi-Line Text Quad Sizing Parity in `buildHudOverlayDrawList`)
- `Native/hud/hud_d3d11_overlay.cpp`:
  - Fixed `buildHudOverlayDrawList()` to size `HudTextCommand` quads by `maxCols * fallbackTextCharWidth` by `lineCount * fallbackTextHeight` (splitting on `'\n'` and stripping trailing `'\r'`), matching `HudD3D11Overlay::drawImpl()` multi-line glyph wrapping so multi-line callbox/HUD labels do not stretch horizontally or squash vertically.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify `"Line 1\r\nLongerLine"` produces a quad sized `80x28` (`10 cols x 2 lines` at `8x14`).

## Verification (Turn 210)
- Build `2917` (`Run-AudioHud.ps1 -Action build -Num 2917`): Release x64 succeeded cleanly (`Exit=0`, `13.85s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2918` (no filter, 88 tests): `88/88` passed (`100%`, `24.97 sec`, `Exit=0`, `audio_hud_synthetic` 3.14s).

## Implemented (Turn 211 - Wrap Sampler Mode for Scrolling HUD Quads)
- `Native/hud/hud_d3d11_overlay.cpp`:
  - Updated `HudD3D11Overlay::drawImpl()` to select `pp::AddressMode::Wrap` for quads whose horizontal UVs extend outside `[0, 1]` (e.g. scrolling `hud_compass` strips wrapping across North 0°/360°), keeping `pp::AddressMode::Clamp` for standard bounded quads and flushing batches on `addressU` transitions.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify clamped `[0, 1]` and wrapping `[0.75, 1.25]` quads sharing the same SRV split into 2 draw calls.

## Verification (Turn 211)
- Build `2919` (`Run-AudioHud.ps1 -Action build -Num 2919`): Release x64 succeeded cleanly (`Exit=0`, `14.91s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2920` (no filter, 88 tests): `88/88` passed (`100%`, `25.47 sec`, `Exit=0`, `audio_hud_synthetic` 3.28s).

## Implemented (Turn 212 - Preserve Un-darkened `spriteTint` for Textured STX Overlay SRVs)
- `Native/hud/hud_d3d11_overlay.hpp` / `Native/hud/hud_d3d11_overlay.cpp`:
  - Added `HudOverlayQuad::spriteTint` storing the pure normalized `sp.tint` RGBA (without multiplying by untextured `defaultColorForCategory()` fallback tints such as dark Optics/scope `{0.06, 0.08, 0.06}` or Radar `{0.15, 0.45, 0.22}`).
  - Populated `spriteTint` in `buildHudOverlayDrawList()` for sprites, text, night vision, and hurt flash overlays while keeping `color` unchanged for untextured fallback quads.
  - Updated `HudD3D11Overlay::drawImpl()` to use `q.spriteTint` when drawing against a real cached STX SRV (`isTextured == true`), ensuring authentic STX artwork renders at full brightness and color fidelity.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to verify `spriteTint` preservation on `hud_compass` and added a WARP D3D11 pixel-readback check confirming a cached white SRV registered as `scope_tint_test` renders bright white (`> 240`) instead of being darkened by the untextured Optics fallback color.

## Verification (Turn 212)
- Build `2922` (`Run-AudioHud.ps1 -Action build -Num 2922`): Release x64 succeeded cleanly (`Exit=0`, `12.91s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2923` (no filter, 88 tests): `88/88` passed (`100%`, `24.80 sec`, `Exit=0`, `audio_hud_synthetic` 3.13s).

## Implemented (Turn 213 - Skip All Untextured Labelled Text Quads)
- `Native/hud/hud_d3d11_overlay.hpp` / `Native/hud/hud_d3d11_overlay.cpp`:
  - Updated `HudD3D11Overlay::drawImpl()` so `setSkipUntexturedTextQuads(true)` (when `renderTextGlyphs_` is false) skips any untextured quad with a non-empty `label` (such as `hud_ammo_text` in `AmmoCounter` and `hud_callbox_text` in `CallBox`), not only `HudOverlayCategory::HudText`, preventing solid placeholder rectangles over ammo/callbox regions.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testHudD3D11OverlayWarp()` to count all untextured `HudText` / labelled quads when verifying `skipUntexturedTextQuads(true)` on the full `drawList`, and added an isolated `skipAllLabels` check covering `hud_time`, `hud_ammo_text`, and `hud_callbox_text`.

## Verification (Turn 213)
- Build `2930` / `2932` (`Run-AudioHud.ps1 -Action build`): Release x64 succeeded cleanly (`2932` `Exit=0`, `12.30s`), building `PreyAudioHud.lib` and `PreyAudioHudTests.exe`.
- Full CTest `2931` (`audio_hud_synthetic` failed 3 glyph assertions due to reusing `textOnly` after appending skip quads; fixed in `audio_hud_tests.cpp`).
- Full CTest `2933` (no filter, 88 tests): `88/88` passed (`100%`, `20.28 sec`, `Exit=0`).

## Implemented (Turn 214 - Enable WASAPI Default on Windows & Verify Live HUD Pixel Output)
- `Native/CMakeLists.txt`:
  - Changed `PREY_AUDIO_ENABLE_WASAPI` default from `OFF` to `${WIN32}` so `PreyAudioHud` (and the native game target linking it) compiles with real `PP_AUDIO_ENABLE_WASAPI=1` shared-mode WASAPI output on Windows by default instead of silently falling back to `SoftwareAudioMixer`.
- `Native/tests/audio_hud_tests.cpp`:
  - Extended `testAudioHudGameLoopHook()` to clear the offscreen 256x256 RTV to black, invoke `AudioHudGameLoopHook::onRenderOverlay`, and read back pixels via a staging texture confirming `litPixels > 100` (verifying the live HUD and 5x7 bitmap text glyphs render visible non-zero pixels on the back buffer, even without pre-loaded STX textures).
- Note on live windowed test (`89707b2e`):
  - Existing CMake build caches configured before this change still hold `PREY_AUDIO_ENABLE_WASAPI:BOOL=OFF`; reconfigure with `-DPREY_AUDIO_ENABLE_WASAPI=ON` (or recreate the cache) so the native game target links real WASAPI output.
  - In windowed mode, the host starts with `startInPlaying = false` (`GameLoopPhase::Menu`), where `FieldRuntime` is not stepped and `ctx.lastTick == nullptr`. Both `AudioHudHook` and `AudioHudGameLoopHook` intentionally draw the live HUD once the game transitions to `Playing` (and optionally `Paused`).

## Verification (Turn 214)
- Reconfigure `3201` / `3203` (`Run-AudioHud.ps1 -Action configure`): regenerated x64 project with `PREY_AUDIO_ENABLE_WASAPI:BOOL=ON` and confirmed `PP_AUDIO_ENABLE_WASAPI=1` in `PreyAudioHud.vcxproj`.
- Build `3204` (`Run-AudioHud.ps1 -Action build -Num 3204`): Release x64 succeeded cleanly (`Exit=0`, `66.18s`), building `PreyAudioHud.lib`, `PreyAudioHudTests.exe`, `PreyGameLoopTests.exe`, `PreyAppShellTests.exe`, and the native game target with `PP_AUDIO_ENABLE_WASAPI=1`.
- Full CTest `3205` (no filter, 90 tests): `90/90` passed (`100%`, `19.86 sec`, `Exit=0`; `audio_hud_synthetic` 3.72s, `game_loop_synthetic` 2.68s).
