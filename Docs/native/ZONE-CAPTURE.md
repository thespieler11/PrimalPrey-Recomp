# Zone Offscreen Capture

`PreyZoneCapture` is a standalone 64-bit Windows offscreen GPU tool in `Native/renderer/zone_capture.cpp`. It parses a zone file, a private flat STX directory, and `Dino.cat`, renders an elevated oblique overview of the real terrain with Direct3D 11, and saves a PNG image through WIC. No window or swapchain is created, and no CTest entry is registered.

## Build Target

`Native/CMakeLists.txt` appends `PreyZoneCapture` inside the 64-bit Windows guard and links `PreyRendererD3D11`, `PreyCore`, `d3d11`, `windowscodecs`, and `ole32`.

## Command Arguments

```text
PreyZoneCapture <zone_file> <stx_folder> <dino_cat> <output_png> [--width W] [--height H]
```

- `<zone_file>` path to a private `.zon` file parsed by `pp::ZoneMap`
- `<stx_folder>` path to a flat private folder containing `.stx` files such as `dddd-name.stx`
- `<dino_cat>` path to a private `Dino.cat` file parsed by `pp::Catalog`
- `<output_png>` destination PNG file path written by WIC
- `--width` and `--height` optional output size in pixels from 64 to 4096 (default 1280 by 720)

The tool enumerates only regular `.stx` files directly inside `<stx_folder>`. It never constructs or opens filesystem paths from metadata strings inside `.zon`, `.cat`, or `.stx` files.

## Terrain Texture Resolution

Direct lookup of zone section 15 texture names against the flat STX folder produces zero matches on real zones, so the tool resolves references through `Dino.cat` before uploading textures.

1. Enumerate regular `.stx` files in `<stx_folder>` in sorted order and strip a leading four-digit `dddd-` prefix when present to build an in-memory `pp::MaterialIndex`.
2. Check for a direct unique match in `pp::MaterialIndex` and record direct match counts separately.
3. Scan `SCatalogItem` records with kind 24 in `Dino.cat` and resolve their `STextureData` child strings (plus a strict unique fallback on item strings if no child resolves) against `pp::MaterialIndex` using exact label, unique basename, unqualified `.stx`, or known source-image extension swap to `.stx`.
4. Match each zone texture reference against kind 24 `SCatalogItem` strings in priority order (exact primary string, exact any string, unique basename, unique stem, then `STextureData` child string). Any conflict or duplicate label ambiguity is rejected as unresolved rather than picking an arbitrary asset.
5. For each uniquely resolved STX file, decode and validate with `pp::StexTexture` and `pp::tryBuildTextureUploadPlan`, trying `DeclaredLevels` first and falling back to `BaseOnly` if lower mips fail span checks, then create the GPU resource with `pp::d3d11::createTexture2DSrv`.

## Offscreen Rendering and Readback

- Device creation requests a hardware D3D11 device at feature level 11.1 or 11.0 with no window and initializes `pp::d3d11::D3D11Renderer`.
- Terrain bounds come from all vertices referenced by layered triangles in `pp::ZoneMap`. An oblique elevated overview camera (34 degrees elevation, 38 degrees azimuth, 46 degrees vertical FOV) fits all eight bounding corners inside the frustum via `pp::buildCameraMatrices`.
- Geometry is built through `pp::buildZoneScene`. Layer 0 uses opaque writes with read-write depth testing. Overlay layers use alpha blending with read-only depth testing and per-corner layer alpha from the zone file.
- Resolved STEX layers receive bright directional sunlight modulation derived from upward-oriented smooth vertex normals so terrain relief stays bright and clear.
- Unresolved texture slots bind a synthetic 1x1 white GPU texture and use explicit bright elevation and slope shaded diagnostic vertex colors (meadow green through ochre and sandstone to alpine cream, blending to bright slate on steep slopes, with subtle tint variation on overlay layers).
- After rendering, the offscreen `R8G8B8A8_UNORM` color target and `D32_FLOAT` depth target are copied to staging textures for CPU readback, converted to opaque 24bpp BGR, and written to PNG with WIC.

## Logged Totals

Each run prints structured key-value lines to standard output covering zone geometry counts, world bounds, flat STX corpus counts, catalog kind 24 counts, direct and catalog binding counts, unresolved reason totals, unique GPU STEX uploads (`declared_mips`, `base_only`, `failed`), draw batch and triangle counts split between real STEX and diagnostic shading, raw zone vertex RGB range, camera placement, depth-based coverage percentage, full-frame and terrain-only mean brightness (Rec.709 luminance in 0 to 255 and normalized 0 to 1), and a per-slot binding summary.

## Uncertainties

- This file and the C++ implementation were written without compiling or running against private game data.
- Actual match counts across `Dino.cat` kind 24 strings and `STextureData` children depend on the exact string layout inside private `Dino.cat` and `.zon` files and need verification on real assets.
- If a private zone stores unusual winding or sparse vertex colors, visual inspection of the captured PNG and the logged raw RGB range will confirm whether shading or camera angles need tuning.
