# Primal Prey native core and viewer

This experimental viewer is outside the current gameplay protocol. Keep builds and test output in a private build directory outside the game installation. The viewer searches upward for Primal Prey/Home and reads model data without changing it. It does not run PrimalPrey.exe. The native lane uses verified scratch copies for tests.

Up and Down change animal. Left and Right rotate. Tab cycles animation clips. Space pauses and Esc exits. The viewer suspends its clock when inactive. Native x64 C++17, software rasterizer and Windows GDI presentation. No legacy DirectDraw device is created.

## Targets

`PreyCore` is a C++17 static library. It contains the asset readers, zone sections 20 and 21 and section 23 corner attribute decoding, offline sound reference join, in-memory WAV PCM16 and ADPCM decoding, and the first vector, tick, start-height and motion helpers. The Windows-only `PreyNative` viewer links that library and owns the window and presentation code. The twelve C++ synthetic tests (`core_synthetic`, `sss_synthetic`, `wave_synthetic`, `wave_decode_synthetic`, `saves_synthetic`, `motion_synthetic`, `bounds_synthetic`, `frame_metadata_synthetic`, `start_height_synthetic`, `sound_refs_synthetic`, `zone_extra_synthetic` and `zone_corners_synthetic`) have no game data dependency. They cover malformed inputs, mesh and catalogue records, model bounds, SSM frame metadata, terrain, sections 20 and 21, section 23 corner attributes, player starts and isolated start-height selection, SSS round trips, motion parameters, audio metadata, in-memory WAV decoding, offline sound references, save parsing, vector arithmetic and tick rollover.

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
| PREY_ZONE_ROOT | Directory of three copied maps | zone_corpus, zone_extra_corpus, zone_corners_corpus |
| PREY_WAVE_ROOT | Directory of 118 copied WAV files | wave_corpus, wave_decode_corpus (plus sound_refs_corpus when PREY_CATALOG and PREY_SSS_ROOT are also set) |
| PREY_MODEL_ROOT | Flat directory of 113 private SSM copies | bounds_corpus, frame_metadata_corpus |
| PREY_ORACLE_IMAGE | Pinned scratch .bin plus Python dependencies described in [PARITY.md](../Docs/native/PARITY.md) | clocks_synthetic, clock_sites, rtti_coverage, oracle_vectors, oracle_compare, start_height_vectors, start_height_compare, motion_vectors, motion_compare, tick_vectors, tick_compare, world_batch_compare |
| PREY_VERIFY_HOME | Copied Home directory | installed_assets |

The Windows `installed_assets` CTest launches the viewer in verification mode, so gated runs exclude it with `-E "^installed_assets$"` and keep outputs in private build trees without launching `PreyNative`. Verification uses the normal upward search when no override is present. The override is ignored during interactive use. Verification writes verification.txt and preview.bmp in the build directory. It checks file counts, mesh references, frame and animation indices, texture payloads, zone starts, a truncated input, and a changing nonempty T. rex walk render. Do not publish game data or generated asset previews with source.

## Architecture evidence

Original build 1.0.0.1, PE x86, SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. The executable contains the following MSVC type names. Subsystem boundaries are inferred from names and imports. Call paths and update order remain unverified.

| Area | Original evidence | Native status |
| --- | --- | --- |
| Host | SApplicationFrame, SMsgHandler, MFC42, GetTickCount, timeGetTime | Independent window, monotonic animation clock |
| Assets | SParser, SMesh, SModelFrame, SAnimation, STextureData | assets.hpp |
| Display | SD3D6Parser, DirectDrawCreateEx | render.hpp implements a separate CPU preview renderer |
| World | SMapDH3, SZoneActor, SActorWorldUpdater | Zone header, actor positions, placement tables, indexed terrain, sections 20 and 21, and section 23 corner attributes |
| Simulation | SClientPhysics, SAnimalWorld, SDinosaurBrain | Unimplemented |
| Audio | SDXSound, SSoundEmitter, DSOUND | Offline WAV container reader, in-memory PCM16/ADPCM decoder and SSS/catalogue sound reference join, playback unimplemented |

## File layout notes

The binary formats use little-endian fields. SSMO, STEX and SMAP short strings use a 16-bit byte length. The catalogue uses one-byte lengths in this build. Unknown fields are skipped explicitly. These interpretations apply to the supplied build only.

- SSMO v1 has seven u16 counts starting at byte 8. They describe vertices, triangles, texture references, frames, clips, groups and model tags. Triangles start at byte 22 with a 36-byte stride. Three u16 indices start at +0, six floats at +8 and group at +32. Each frame has eight opaque bytes, a name, one byte per group, then XYZ float triples. Clips carry u16 frame lists and separate float durations. Group records bind named skins to textures. The viewer uses the first binding and interpolates frames. Group visibility and exact playback rules need comparison.
- STEX v1 uses dimensions at offsets 16 and 20, mip count at 24 and tag and region counts at 32 and 36. After the second signature, tag pairs and regions comes a format string, 1112 bytes of descriptor data, additional tags and 36-byte mip entries. Base color and alpha offsets are at +28 and +32 in each entry. Formats 888, 8888, 555 and 5551 are supported. Only the highest resolution is decoded. Alpha uses a cutoff. Color, alpha and lighting parity remain unverified.
- [SMAP 02 02](../Docs/native/ZON-SPEC.md) stores indexed terrain. Use `terrainStart()` for X, Y, Z in raw map units. `ZoneMap::playerStarts()` gives the initial gameplay vectors with Y zeroed, before selection or physics. No ground snapping is applied.
- [SSS](../Docs/native/SSS-SPEC.md) and [Dino.cat](../Docs/native/CATALOG.md) have read-only C++ readers. Their independent static checks are separate from the C++ corpus tests.
- [WAVE](../Docs/native/AUDIO.md) retains byte spans and sample counts for mono PCM16 and Microsoft ADPCM, decodes both encodings in memory (`wave_decode_synthetic`, `wave_decode_corpus`) and joins SSS sound fields to WAV basenames and catalogue records (`sound_refs_synthetic`, `sound_refs_corpus`). No audio device, listening or playback is involved.
- [Save readers](../Docs/native/SAVES.md) take in-memory text. `saves_synthetic` uses invented fixtures only. No path to a live save directory is accepted.
- [Animal motion fields](../Docs/native/PHYSICS.md) preserve all eight components of each tuning list. `motion_synthetic` includes threshold and interpolation checks.

## Next milestone

See the [native lane status](../Docs/native/STATUS.md) and [parity ledger](../Docs/native/PARITY.md) for current evidence, open boundaries and blockers. On 2026-12-16, gated Release CTest runs (`-E "^installed_assets$"`) in separate private x64 and Win32 trees progressed from 18/18 (bounds and frame metadata) through 19/19 (`rtti_coverage`), 22/22 (`start_height_*`), 24/24 (`motion_*`), 26/26 (`sound_refs_*`), 27/27 (`world_batch_compare`), 29/29 (`tick_*`), 31/31 (`zone_extra_*`), 33/33 (`zone_corners_*`) and, after repairing run 54 x64 `wave_decode_synthetic` in commit `3995340`, 35/35 with zero failures on both architectures (runs 56 and 58). The 35/35 suites cover all 12 C++ synthetic tests, 11 corpus checks and 12 pinned-image checks, including 22 clock fixtures, 26/26 intact clock sites, 362/329/326 static RTTI checks with 33 documented exceptions, 68/68 bit-exact checks on each of the three pure vector helpers, 256/256 bit-exact start-height cases, 216/216 bit-exact motion cases, 144/144 bit-exact elapsed-tick cases, 5/5 synthetic world batch setup checks before COM calls, 657,309 zone layer corners and 118 decoded WAV files per architecture. `PreyNative` built on both architectures without launching, and `installed_assets` remains excluded under hold with no viewer or game launches scheduled. M0 parity evidence is bounded to those measured core checks and builds with known gaps open and no external vtable or RNG completeness claims, the viewer cannot validate gameplay stability, and next work covers M2 scene batches from decoded zone UVs and model geometry plus a compile-only x64 D3D11 static library.
