# Zone Offscreen Capture

`PreyZoneCapture` is a standalone 64-bit Windows offscreen GPU tool in `Native/renderer/zone_capture.cpp`. It parses a zone file, a private flat STX directory, and `Dino.cat`, renders an elevated oblique overview of the real terrain with Direct3D 11, and saves a PNG image through WIC. No window or swapchain is created, and no CTest entry is registered.

## Build Target

`Native/CMakeLists.txt` appends `PreyZoneCapture` inside the 64-bit Windows guard and links `PreyRendererD3D11`, `PreyCore`, `d3d11`, `windowscodecs`, and `ole32`.

## Command Arguments

```text
PreyZoneCapture <zone_file> <stx_folder> <dino_cat> <output_png> [--width W] [--height H] [--scope FILE]
```

- `<zone_file>` path to a private `.zon` file parsed by `pp::ZoneMap`
- `<stx_folder>` path to a flat private folder containing `.stx` files such as `dddd-name.stx`
- `<dino_cat>` path to a private `Dino.cat` file parsed by `pp::Catalog`
- `<output_png>` destination PNG file path written by WIC
- `--width` and `--height` optional output size in pixels from 64 to 4096 (default 1280 by 720)
- `--scope` optional path to a trusted ASCII text file listing flat `.stx` filenames (one per line, CRLF or LF) approved by the caller to disambiguate ambiguous `kind 24` `GroundTexture` catalog slots

The tool enumerates only regular `.stx` files directly inside `<stx_folder>`. It never constructs or opens filesystem paths from metadata strings inside `.zon`, `.cat`, or `.stx` files, or from entries inside `--scope`. Every `--scope` line is validated in memory as printable ASCII with no path syntax, exact match against enumerated `.stx` filenames, and no duplicates.

## Terrain Texture Resolution

Direct lookup of zone section 15 texture names against the flat STX folder produces zero matches on real zones because zone names use composite catalog identifiers such as `GroundTexture-white_marble--24-0` or `GroundTexture-igneous rock--24-0`. The tool resolves references strictly through `Dino.cat` before uploading textures.

1. Enumerate regular `.stx` files in `<stx_folder>` in sorted order and strip a leading four-digit `dddd-` prefix when present to build an in-memory `pp::MaterialIndex`.
2. Check for a direct unique match in `pp::MaterialIndex` and record direct match counts separately.
3. Scan `SCatalogItem` records with kind 24 in `Dino.cat` and resolve their `STextureData` child strings strictly uniquely against `pp::MaterialIndex` using exact label, unique basename, unqualified `.stx`, or known source-image extension swap to `.stx`. Multiple conflicting STX resolutions for one item are rejected as ambiguous rather than guessing.
4. When `--scope` is omitted, default resolution is unchanged. When `--scope` is supplied, only an ambiguous `kind 24` `GroundTexture` item checks its candidate matches against the caller-approved subset of enumerated `.stx` entries, resolving only when exactly one scoped candidate matches. Direct lookups, non-`GroundTexture` items, missing files, and multi-record catalog collisions never use `--scope`, and ambiguous items with zero or multiple scoped matches stay unresolved diagnostic slots.
5. Build exact ASCII casefolded composite keys for each kind 24 `SCatalogItem` from `strings[0] + "-" + strings[1] + "-" + strings[2] + "-24-0"` when three or more strings are present (producing `--24-0` when `strings[2]` is empty), or `strings[0] + "-" + strings[1] + "--24-0"` when only two strings are present. When `strings[2]` is non-empty, also index the two-part `--24-0` key in a secondary exact table checked only if the full composite table has no entry. Every lookup requires a unique kind 24 catalog record with no fuzzy matching, no stem or basename guesses, and no item-string STX fallback.
6. For each uniquely resolved STX file, decode and validate with `pp::StexTexture` and `pp::tryBuildTextureUploadPlan`, trying `DeclaredLevels` first and falling back to `BaseOnly` if lower mips fail span checks, then create the GPU resource with `pp::d3d11::createTexture2DSrv`.

## Offscreen Rendering and Readback

- Device creation requests a hardware D3D11 device at feature level 11.1 or 11.0 with no window and initializes `pp::d3d11::D3D11Renderer`.
- Terrain bounds and actual rendered vertex positions come from all vertices referenced by layered triangles in `pp::ZoneMap`.
- The overview camera aligns the wider horizontal terrain span across the viewport width and picks the cardinal direction where terrain elevation rises away from the camera. It views from 56 degrees elevation with a 42 degree vertical FOV, closer to top-down to push real terrain coverage well above 40 percent on 16 by 9 captures while preserving natural perspective depth.
- Camera target centering and distance tightening iterate over the actual rendered terrain vertices to fit projected NDC bounds inside `[-0.88, +0.88]` (6 percent margins on every edge), then verify and guard the final fit through `pp::buildCameraMatrices`, `pp::transformToClip`, and `pp::perspectiveDivide`.
- Geometry is built through `pp::buildZoneScene`. Layer 0 uses opaque writes with read-write depth testing. Overlay layers use alpha blending with read-only depth testing and per-corner layer alpha from the zone file.
- Resolved STEX layers receive bright camera-relative upper-left raking daylight with warm sunlit highlights, cool sky-lit shadows, and subtle elevation lift from upward-oriented smooth vertex normals so real textures stay bright with clear terrain relief and depth.
- Unresolved texture slots bind a synthetic 1x1 white GPU texture and use explicit bright elevation and slope shaded diagnostic vertex colors (meadow green through ochre and sandstone to alpine cream, blending to bright slate on steep slopes, with subtle tint variation on overlay layers).
- After rendering, the offscreen `R8G8B8A8_UNORM` color target and `D32_FLOAT` depth target are copied to staging textures for CPU readback, converted to opaque 24bpp BGR, and written to PNG with WIC.

## Logged Totals

Each run prints structured key-value lines to standard output covering zone geometry counts, world bounds, flat STX corpus counts (including `scoped_files`), catalog kind 24 counts (including `kind24_scoped_stx`), direct and exact composite catalog binding counts (`catalog_composite_full`, `catalog_composite_two_part`, and numeric `scoped`), unresolved reason totals, unique GPU STEX uploads (`declared_mips`, `base_only`, `failed`), draw batch and triangle counts split between real STEX and diagnostic shading, raw zone vertex RGB range, camera placement (`elev_deg`, `azim_deg`, `fov_y_deg`, `proj_ndc_x`, `proj_ndc_y`), depth-based coverage percentage, full-frame and terrain-only mean brightness (Rec.709 luminance in 0 to 255 and normalized 0 to 1), and a per-slot binding summary (tagging scoped bindings with `scoped=1`).

## Uncertainties

- This file and the C++ updates were edited without building or running against private game data.
- `--scope` validation and disambiguation for colliding Dirt and Water textures against Particles need runtime verification with caller-supplied verified filename lists on real zones.
- Whether real `Dino.cat` kind 24 records populate `strings[2]` as empty or non-empty and whether every child `STextureData` string resolves uniquely through `pp::MaterialIndex` require verification on private assets.
- Actual pixel coverage percentage and brightness depend on the real terrain footprint, relief range, and STEX texture albedo of each tested zone.
