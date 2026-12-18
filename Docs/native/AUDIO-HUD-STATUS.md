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

## Open / Next Steps
1. Disassemble `SDXSound` (`005C7B24`) and `SSoundEmitter` (`005C7C68`) to replace placeholder 3D attenuation/rolloff constants with exact `PrimalPrey.exe` parity.
2. Add optional Windows WASAPI / XAudio2 implementation of `IAudioBackend` behind a compile-time flag.
3. Expand `hud_layout` with `SDECrosshair` (`005C1B30`) draw-path pixel dimensions, radar disc widget commands, and bitmap font glyph metrics extracted from `stx/` textures.
