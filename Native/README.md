# Primal Prey native core and viewer

This experimental viewer is outside the current gameplay protocol. Keep builds and test output in a private build directory outside the game installation. The viewer searches upward for Primal Prey/Home and reads model data without changing it. It does not run PrimalPrey.exe. The native lane uses verified scratch copies for tests.

Up and Down change animal. Left and Right rotate. Tab cycles animation clips. Space pauses and Esc exits. The viewer suspends its clock when inactive. Native x64 C++17, software rasterizer and Windows GDI presentation. No legacy DirectDraw device is created.

## Targets

`PreyCore` is a C++17 static library. It contains the asset readers, portable STEX v1 reader (`core/stex.hpp`), zone sections 20 and 21 and section 23 corner attribute decoding, offline sound reference join, in-memory WAV PCM16 and ADPCM decoding, M2 portable scene batches (`core/scene.hpp`), portable scene camera math (`core/camera.hpp`), offline material resolution (`core/materials.hpp`), CPU-validated texture upload plans (`core/texture_upload.hpp`), and the first vector, tick, start-height and motion helpers. On 64-bit Windows only, `PreyRendererD3D11` is a separate static library containing the offscreen D3D11 renderer (`renderer/d3d11.hpp`), shared inline HLSL (`renderer/scene_shaders.hpp`) and texture upload adapter (`renderer/texture_upload.hpp`), linked by no CTest target, and commit `89e174c` added the x64 terrain capture tool `PreyZoneCapture` (`renderer/zone_capture.cpp`, documented in [ZONE-CAPTURE.md](../Docs/native/ZONE-CAPTURE.md)). The Windows-only `PreyNative` viewer links `PreyCore` and owns the window and presentation code. Eighteen committed portable C++ synthetic tests (`core_synthetic`, `sss_synthetic`, `wave_synthetic`, `wave_decode_synthetic`, `saves_synthetic`, `motion_synthetic`, `bounds_synthetic`, `frame_metadata_synthetic`, `start_height_synthetic`, `sound_refs_synthetic`, `zone_extra_synthetic`, `zone_corners_synthetic`, `scene_synthetic`, `scene_range_synthetic`, `stex_synthetic`, `camera_synthetic`, `materials_synthetic` and `texture_upload_synthetic`) plus the committed x64 CPU HLSL compile check (`scene_shader_compile`) have no game data dependency.

## Offline evidence

From the repository root in an existing PowerShell session, the following command runs the static checks against a private archive, its matching manifest, a hash-pinned scratch image and the installed Windows SDK. All three variables must point to existing private copies. Supply `-SdkUm` if the SDK headers are in another directory.

~~~powershell
& ./Tools/native/Test-NativeLane.ps1 -Archive $archive -Manifest $manifest -ScratchImage $image
~~~

This checks symbols, clocks, [Direct3D 7 state and vertex submission](../Docs/native/RENDER-SPEC.md), saves, scripts, audio, motion parameters, catalogue and zone records. No game, build or emulator starts. It does not establish C++ parity.

Build in separate directories for each architecture under the host guard (`NOT_GAMING`, idle at least 5 minutes, `ACQUIRED`, hidden `BelowNormal` priority, `-j 8`, `RELEASED` in `finally`), excluding `installed_assets` while viewer and game launches remain under hold. Building the viewer is optional. The core and synthetic tests can also be built on a Mac with `-DPREY_BUILD_VIEWER=OFF` and the host's default generator.

## Rebuild from Native in PowerShell

~~~powershell
cmake -S . -B build/x64 -G "Visual Studio 17 2022" -A x64
cmake --build build/x64 --config Release
cmake -S . -B build/x86 -G "Visual Studio 17 2022" -A Win32
cmake --build build/x86 --config Release
~~~

### Private test inputs

Use only verified private copies. All paths below are CMake cache entries. The portable tests with private inputs are registered only when the matching path is set. The Windows viewer test is registered whenever the viewer and testing are enabled.

| Cache entry | Input | CTest |
| --- | --- | --- |
| PREY_SSS_ROOT | Directory of 14 copied scripts | sss_corpus, motion_corpus |
| PREY_CATALOG | Copied Dino.cat file | catalog_corpus |
| PREY_ZONE_ROOT | Directory of three copied maps | zone_corpus, zone_extra_corpus, zone_corners_corpus, scene_zone_corpus, camera_zone_corpus |
| PREY_WAVE_ROOT | Directory of 118 copied WAV files | wave_corpus, wave_decode_corpus (plus sound_refs_corpus when PREY_CATALOG and PREY_SSS_ROOT are also set) |
| PREY_MODEL_ROOT | Flat directory of 113 private SSM copies | bounds_corpus, frame_metadata_corpus, scene_model_corpus (plus materials_corpus when PREY_ZONE_ROOT and PREY_TEXTURE_ROOT are also set) |
| PREY_TEXTURE_ROOT | Flat directory of 307 staged STX copies (303 distinct basenames with ordinal prefixes, defaulted from `$env:PREY_TEXTURE_ROOT` when set) | stex_corpus, texture_upload_corpus (plus materials_corpus when PREY_MODEL_ROOT and PREY_ZONE_ROOT are also set) |
| PREY_ORACLE_IMAGE | Pinned scratch .bin plus Python dependencies described in [PARITY.md](../Docs/native/PARITY.md) | 12 tests enabled by PREY_ORACLE_IMAGE (`clocks_synthetic`, `clock_sites`, `rtti_coverage`, `oracle_vectors`, `oracle_compare`, `start_height_vectors`, `start_height_compare`, `motion_vectors`, `motion_compare`, `tick_vectors`, `tick_compare`, `world_batch_compare`) |
| PREY_VERIFY_HOME | Copied Home directory | installed_assets |

The Windows `installed_assets` CTest launches the viewer in verification mode, so gated runs exclude it with `-E "^installed_assets$"` and keep outputs in private build trees without launching `PreyNative`. Verification uses the normal upward search when no override is present. The override is ignored during interactive use. Verification writes verification.txt and preview.bmp in the build directory. It checks file counts, mesh references, frame and animation indices, texture payloads, zone starts, a truncated input, and a changing nonempty T. rex walk render. Do not publish game data or generated asset previews with source.

## Architecture evidence

Original build 1.0.0.1, PE x86, SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. The executable contains the following MSVC type names. Subsystem boundaries are inferred from names and imports. Call paths and update order remain unverified.

| Area | Original evidence | Native status |
| --- | --- | --- |
| Host | SApplicationFrame, SMsgHandler, MFC42, GetTickCount, timeGetTime | Independent window, monotonic animation clock |
| Assets | SParser, SMesh, SModelFrame, SAnimation, STextureData | assets.hpp, core/stex.hpp, core/materials.hpp, core/texture_upload.hpp |
| Display | SD3D6Parser, DirectDrawCreateEx | render.hpp CPU preview renderer, core/scene.hpp portable batches, core/camera.hpp portable camera, x64 PreyRendererD3D11 and PreyZoneCapture diagnostic capture tool (0/13 real bindings, no visual parity) |
| World | SMapDH3, SZoneActor, SActorWorldUpdater | Zone header, actor positions, placement tables, indexed terrain, sections 20 and 21, and section 23 corner attributes |
| Simulation | SClientPhysics, SAnimalWorld, SDinosaurBrain | Unimplemented |
| Audio | SDXSound, SSoundEmitter, DSOUND | Offline WAV container reader, in-memory PCM16/ADPCM decoder and SSS/catalogue sound reference join, playback unimplemented |

## File layout notes

The binary formats use little-endian fields. SSMO, STEX and SMAP short strings use a 16-bit byte length. The catalogue uses one-byte lengths in this build. Unknown fields are skipped explicitly. These interpretations apply to the supplied build only.

- SSMO v1 has seven u16 counts starting at byte 8. They describe vertices, triangles, texture references, frames, clips, groups and model tags. Triangles start at byte 22 with a 36-byte stride. Three u16 indices start at +0, six floats at +8 and group at +32. Each frame has eight opaque bytes, a name, one byte per group, then XYZ float triples. Clips carry u16 frame lists and separate float durations. Group records bind named skins to textures. The viewer uses the first binding and interpolates frames. Group visibility and exact playback rules need comparison.
- [STEX v1](../Docs/native/STEX.md) uses dimensions at offsets 16 and 20, mip count at 24 and tag and region counts at 32 and 36. After the second signature, tag pairs and regions comes a format string, 1112 bytes of descriptor data, additional tags and 36-byte mip entries. Base color and alpha offsets are at +28 and +32 in each entry. Formats 888, 8888, 555 and 5551 are supported. `assets.hpp` (`pp::texture()`) decodes only the base level with an alpha cutoff for the viewer, while `core/stex.hpp` (`StexTexture`) decodes all declared mip levels non-destructively with raw 8-bit alpha masks and matched `pp::texture()` in memory across all 307 staged private `.stx` files (`exact_base_matches=307`, 458 valid lower mips, zero gap or trailing bytes, zero packed top bits) with no viewer launch. [MATERIALS.md](../Docs/native/MATERIALS.md) and [TEXTURE-UPLOAD.md](../Docs/native/TEXTURE-UPLOAD.md) document direct-label material matching and CPU-validated RGBA8 upload handoff plans. Live GPU upload, color, per-format `5551` mask interpretation and lighting parity remain unverified.
- [SMAP 02 02](../Docs/native/ZON-SPEC.md) stores indexed terrain. Use `terrainStart()` for X, Y, Z in raw map units. `ZoneMap::playerStarts()` gives the initial gameplay vectors with Y zeroed, before selection or physics. No ground snapping is applied.
- [SSS](../Docs/native/SSS-SPEC.md) and [Dino.cat](../Docs/native/CATALOG.md) have read-only C++ readers. Their independent static checks are separate from the C++ corpus tests.
- [WAVE](../Docs/native/AUDIO.md) retains byte spans and sample counts for mono PCM16 and Microsoft ADPCM, decodes both encodings in memory (`wave_decode_synthetic`, `wave_decode_corpus`) and joins SSS sound fields to WAV basenames and catalogue records (`sound_refs_synthetic`, `sound_refs_corpus`). No audio device, listening or playback is involved.
- [Save readers](../Docs/native/SAVES.md) take in-memory text. `saves_synthetic` uses invented fixtures only. No path to a live save directory is accepted.
- [Animal motion fields](../Docs/native/PHYSICS.md) preserve all eight components of each tuning list. `motion_synthetic` includes threshold and interpolation checks.

## Next milestone

See the [native lane status](../Docs/native/STATUS.md) and [parity ledger](../Docs/native/PARITY.md) for the full 86-run ledger, two locked x64 Release capture runs, measured totals, open boundaries and blockers. On 2026-12-16, gated Release CTest runs (`-E "^installed_assets$"`) reached 38/38 green on both x64 and Win32 in runs 60 and 62 (`5880e79`), exited 8 across runs 64 through 82 solely from two uncommitted draft SSMO fixtures (`scene_range_synthetic` and `camera_synthetic`), and returned to full green in runs 84 (48/48 x64, exit 0) and 86 (47/47 Win32, exit 0) after commit `89e174c` accepted the repaired fixtures (retaining malformed 3-byte one-group SSMO rejection) and `PreyZoneCapture` (`renderer/zone_capture.cpp`). Passing suites cover 18 committed portable synthetic tests, 1 committed x64 CPU HLSL compile check, 17 corpus checks (including `scene_*`, `camera_zone_corpus`, `stex_corpus`, `materials_corpus` and `texture_upload_corpus` over the 307 staged `.stx` files) and 12 tests enabled by `PREY_ORACLE_IMAGE`, with all earlier helper totals identical (68/68 each vector helper, 256/256 start height, 216/216 motion, 144/144 elapsed ticks and 5/5 world batch arguments). After the away window lifted the capture hold, two locked x64 Release runs invoked `PreyZoneCapture.exe` outside CTest, with the first run exiting 1 on literal `${zone}` and `${tag}` placeholders (zone file not found) and the second exiting 0 to write diagnostic `H:\PP-scratch\native\captures\terrain13a.png` (43,806 triangles, 105,657 layers, 0/13 real bindings, 14.07% coverage, luma 163.59, no original game launch or visual parity). `PreyNative` built on both architectures without launching, and `installed_assets` and original game builds remain under hold. Next M2 work covers zone texture resolution, terrain lookup, real original `PlayerStart` camera parameters, visibility rules, model selection and frame parity evidence.
