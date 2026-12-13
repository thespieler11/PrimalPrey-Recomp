# Primal Prey native reconstruction · first milestone

Run build/Release/PreyNative.exe. Keep the binary below the project root beside the existing Primal Prey folder. The viewer finds Home relative to the executable and reads installed assets in place. It uses no code from PrimalPrey.exe and does not modify game data. Progress and profiles are irrelevant to the viewer.

Up and Down change animal. Left and Right rotate. Tab cycles animation clips. Space pauses and Esc exits. The viewer suspends its clock when inactive. Native x64 C++17, software rasterizer and Windows GDI presentation. No legacy DirectDraw device is created.

## Rebuild from Native in PowerShell

~~~powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
~~~

CTest reads the supplied corpus, writes verification.txt and renders preview.bmp locally. It checks file counts, mesh references, frame and animation indices, texture payloads, zone starts, a truncated input, and a changing nonempty T. rex walk render. The --smoke option exercises window creation, clip selection, rotation, model changes and automatic shutdown. Do not publish game data or generated asset previews with source.

## Architecture evidence

Original build 1.0.0.1, PE x86, SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278. The executable contains the following MSVC type names. Subsystem boundaries are inferred from names and imports. Call paths and update order remain unverified.

| Area | Original evidence | Native status |
| --- | --- | --- |
| Host | SApplicationFrame, SMsgHandler, MFC42, GetTickCount, timeGetTime | Independent window, monotonic animation clock |
| Assets | SParser, SMesh, SModelFrame, SAnimation, STextureData | assets.hpp |
| Display | SD3D6Parser, DirectDrawCreateEx | render.hpp implements a separate CPU preview renderer |
| World | SMapDH3, SZoneActor, SActorWorldUpdater | Zone header, tags and first spawn |
| Simulation | SClientPhysics, SAnimalWorld, SDinosaurBrain | Unimplemented |
| Audio | SDXSound, SSoundEmitter, DSOUND | Unimplemented |

## File layout notes

All numeric fields here are little-endian. Short strings use a 16-bit byte length. Unknown fields are skipped explicitly. These interpretations apply to the installed build only.

- SSMO v1 has seven u16 counts starting at byte 8. They describe vertices, triangles, texture references, frames, clips, groups and model tags. Triangles start at byte 22 with a 36-byte stride. Three u16 indices start at +0, six floats at +8 and group at +32. Each frame has eight opaque bytes, a name, one byte per group, then XYZ float triples. Clips carry u16 frame lists and separate float durations. Group records bind named skins to textures. The viewer uses the first binding and interpolates frames. Group visibility and exact playback rules need comparison.
- STEX v1 uses dimensions at offsets 16 and 20, mip count at 24 and tag and region counts at 32 and 36. After the second signature, tag pairs and regions comes a format string, 1112 bytes of descriptor data, additional tags and 36-byte mip entries. Base color and alpha offsets are at +28 and +32 in each entry. Formats 888, 8888, 555 and 5551 are supported. Only the highest resolution is decoded. Alpha uses a cutoff. Color, alpha and lighting parity remain unverified.
- SMAP 02 02 starts with two u32 grid dimensions at +6, then a float at +14 treated provisionally as scale. At +44 a u32 counts metadata pairs whose two lengths precede both strings. Ten bytes later after the metadata comes the PlayerStart name and three floats. The grid dimensions do not establish terrain sample spacing.

## Next milestone

Trace the zone object sections and terrain records, validate shared edges and coordinate axes against PlayerStart, then render a fixed spawn view with the existing native models. Compare camera position and scale with the original before implementing collision. The original access violation remains a separate regression case. This viewer cannot establish its cause or validate gameplay stability.
