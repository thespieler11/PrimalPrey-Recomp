# Primal Prey graphics remaster plan

Preserve the 4:3 composition, artwork, visibility and motion. A change earns its place only if Clint sees a repeatable improvement and matched comparisons show no regression. Keep a selectable reference throughout. Leave Phase 1 unchanged.

## Verified

**The old “windowed” profile is fullscreen by configuration.** In `Lab/profiles/legacy-fullscreen-request`, `gfx_fullscreen "1"`, `[General] FullScreenMode = true` and `[DirectX] AppControlledScreenMode = true` are set. The game config, wrapper config and trophy file each match the 20261213-161014 incident by SHA-256. [Play-Test A/B](../../PHASE-1.md) calls this input set `incident-fullscreen-request`. The historical mixed request paired game 0 with wrapper true. Preserve historical evidence paths.

| Evidence | What it establishes |
|---|---|
| [Incident comparison](../../TRIAGE.md) and local config | Game width/height 1152×864, separate `gfx_res "640 480"`, 16-bit game color, W-buffering, fog, actor shadows and terrain blending enabled. Both size pairs are 4:3. The installation's default config is a different starting point. |
| [Static review](../../STABILITY-PLAN.md), [incident modules](../../TRIAGE.md) and local file properties | x86 DirectDraw entry points. December includes local DDraw.dll and D3DImm.dll plus system ddraw. Both local files match the manifest and report 4.7.1.3000. Earlier system D3DIM700.DLL faults and the December executable fault have distinct sites. |
| Installed dgVoodoo.conf | Schema marker `0x270`, output `bestavailable`, scaling unspecified, DirectX resolution unforced, app-driven filtering and AA, mipmaps available, forced VSync, 128 MB advertised VRAM, render-target scaling/MSAA enabled. Brightness, color and contrast are 100. |
| [Candidate checks](../../staged/graphics/README.md) | G0–G5 produce pinned config pairs in memory. Only G2 changes game config. No changes applied. |
| [Native format notes](../../Native/README.md) and [metadata scanner](../../staged/graphics/stx_inventory.py) | 307 STEX v1 files passed header, pitch, successive color/alpha range and final size checks. Formats comprise 217 × 888, 87 × 8888, 1 × 555 and 2 × 5551. 213 have one level and 94 have multiple levels, up to seven. 72 have region records. |

Follow-up work established four further results.

- The [PNG converter](../../Tools/stx/README.md) rebuilt all 307 STX files byte for byte across 765 mip levels. 210 files declare external storage.
- The [eight-sample study](samples/README.md) compares waifu2x with the original art and a Lanczos control, plus a Real-ESRGAN comparison for mud. Keep the originals in use.
- The [ENGINE handoff](../../AGENT_COMMS/lanes/graphics-engine.md) traces the parser to a Direct3D7 projection path. Saved incident camera parameters read 55, 55, 1, 1267. Both saved rectangles are 1152×864.
- The [hunt visibility trace](HUNT_VISIBILITY.md) locates a CPU grid selection before BeginScene and a processed world draw using XYZRHW. At 55° the modeled outer bearings sit inside the proposed 3440×1440 view by 1.505° on each side. Preserve the wider grid and track vertex provenance before considering any matrix change.
- The [pitch and roll study](HUNT_PITCH.md) found a synthetic tilted view where the original and wider grid sweeps together miss an elevated point. Check the full tilted view against terrain and object bounds before approving any wider projection.
- The [mesh check](HUNT_MESH.md) verifies the spatial index for all three maps. The [triangle study](HUNT_FACES.md) found residual omissions only in steep synthetic poses after combining sweeps. Check reachable pitch, actual draw eligibility and projected column coverage before any wider route advances.
- The [capacity study](HUNT_CAPACITY.md) found that the same span can have a smaller budget after camera restoration. Recheck list pointers and capacities at transitions. Reject the wider route as a whole if its full selection cannot fit.
- The [draw-list study](HUNT_SUBSETS.md) traces a loader conversion and separate paths for face data and linked objects. Validate the converted groups, water and dynamic objects before judging coverage from raw map triangles.

Recheck the layout without reading pixel values or exporting assets from the graphics root:

```powershell
python -B staged/graphics/stx_inventory.py 'H:\Primal Prey Recomp\Primal Prey\Home'
```

## Not verified

- Effective render sizes in menu and hunt, display exclusivity, device interface version, chosen backend, scaling quality, actual MSAA/AF and presentation cadence. Loaded modules alone cannot answer these questions.
- Effective displayed camera angles, HUD coordinate system, input mapping, color transfer, alpha interpretation, region units and the engine's texture limits. The CPU viewer's base-level interpretation is provisional.
- No live graphics trial, stability fix, resized STX deployment or release clearance. None of the candidates is a production recommendation.

## Assumptions

### 1. Establish a repeatable picture

After the lead clears Phase 1 and Clint approves a comparison, follow the [Clint card](../../staged/graphics/PLAY_TEST.md) and [integration and rollback notes](../../staged/graphics/README.md). First compare G0 against G1. Record the same menu and stationary hunt view, then the same motion. Keep desktop, driver, weather, mission, trophy state, detail settings and capture conditions matched. Flag scene differences. Use existing local evidence or separately approved capture only.

Inspect both at native display size and at matched scene scale. Compare small text, the whole HUD, circular shapes, distant treelines, ground, transparent edges, shadow contacts, fog and water. Retain the incident's detail, vegetation density, distances, texture quality and effects. Never trade away a detail setting to meet a performance target. If G1 fails, hold dependent profiles and return to G0 for investigation.

### 2. DirectDraw, D3D7 and the wrapper

Keep the installed x86 DDraw/D3DImm pair together. Treat the D3D7-era Direct3D Immediate Mode (D3DIM) route as a working hypothesis. Verify full module paths and hashes during the hunt. Record system D3DIM700 separately if present. Preserve D3D8/9 files, output API, advertised card, VRAM and depth settings. No DLL swaps, global overrides, driver changes or Glide edits. If later warranted, compare a coherent wrapper release in a separate approved trial after reviewing its schema and rights.

Use the installed file's own setting vocabulary. The [dgVoodoo general guide, sections 6–9 and 12](https://dege.freeweb.hu/dgVoodoo2/ReadmeGeneral/) explains resolution multipliers, window attributes and potential forcing artifacts. It covers a newer release. Verify behavior locally before promotion.

| Pair | Question and decision |
|---|---|
| G0 → G1 | Does `stretched_ar` fit the entire frame proportionally? Expect centered side bars on wide screens. Reject stretched circles, lost edges, softer lettering or shifted pointer hits. |
| G1 → G2 | Can both sides request a true borderless window? Game 0, wrapper fullscreen false, app control false, centered, `borderless, fullscreensize`. No topmost, Alt+Enter or capture change. Check at menu and in play. |
| G1 → G3 | Does DirectX `Resolution = 2x` improve geometry? A 1152×864 input implies 2304×1728 and 640×480 implies 1280×960 if honored. Verify render targets independently of output size. Reject HUD softness, blit seams or missing effects. |
| G1 → G4 | Does 4× MSAA improve silhouettes without foliage fringes, missing alpha, overlay errors or worse cadence? Inspect offscreen effects because render-target scaling/MSAA is enabled. |
| G1 → G5 | Does 8× AF improve oblique terrain in motion without shimmer, atlas bleed or changed sprites? Keep mipmaps. Try 16× separately only if justified. |

For G2 require a frameless window, centered client area covering the intended display in physical pixels, unchanged desktop mode and correctly mapped input. Ask the lead for matching window style, client/monitor bounds and independent presentation evidence such as swap-chain fullscreen state if available. Record a borderless **request** until evidence distinguishes a window from exclusive presentation. Recheck after the menu changes resolution. Never infer mode from a screenshot alone. If native windowing ignores wrapper sizing, stop and design a separate comparison.

### 3. Resolution and genuine widescreen

Keep game width/height and `gfx_res` untouched in this series. Later measure the menu and hunt separately, mapping each size field to its actual viewport and checking post-exit rewrites. Use proportional 4:3 fit as the safe option. At 1920×1080 that gives 1440×1080 with 240 pixels per side. At 2560×1440 it gives 1920×1440 with 320 per side. Do not stretch or crop to fill.

For a future camera implementation, measure the reference perspective from matched landmarks before setting any angle. The [build-specific analysis](../../AGENT_COMMS/lanes/graphics-engine.md) supersedes the generic square-pixel formula. The existing raster computes the vertical angle by multiplying the horizontal angle by height/width. Preserve both original center scales when extending the sides (Hor+). Compute in radians using the same camera state at 4:3 and viewport aspect A.

```text
V(A) = V0                             V0 = H0 × 3/4 in the traced routine
H(A) = 2 atan((A / (4/3)) × tan(H0 / 2))
M11  = reference.M11 × (4/3) / A     M22 = reference.M22
```

Require the 4:3 identity, identical vertical framing and matching center landmarks at 16:9, 16:10 and ultrawide. Check culling, sky boundaries, fog distance, LOD, near clipping and every camera transition. Avoid revealing empty edges. Keep artwork-driven menus, fixed cutaways and unsupported views at their original aspect.

Draw HUD and menus in a separate centered reference canvas. Measure its actual logical width and height `w,h`. Fit with `s = min(W/w, H/h)` and offsets `((W−sw)/2, (H−sh)/2)`. Invert that transform for pointer hits after DPI conversion, ignoring the bars. Keep icons proportional, preserve center alignment and check corner targets, glyph spacing and clipping. Coordinate any implementation with controls. Only move edge anchors after Clint approves.

### 4. VSync and frame pacing

Keep DirectX VSync forced throughout G0–G5. Separate frame delivery from simulation speed. For an approved measurement pass record refresh, VRR state, backend, timestamp source, route, display intervals, p50/p95/p99, missed refreshes and longest hitch. Compare movement endpoints and audio timing over equal gameplay seconds. Pair instrumented runs with a control to check measurement overhead. The existing process sampler cannot measure frames.

Compare repeated reference runs first to establish normal variation. Hold any candidate with new tearing, hitching, latency, speed change or worse tail intervals outside that variation. If needed, stage one independent pacing experiment at a measured sustainable cadence. Keep sync on, use one limiter and avoid unverified wrapper keys. Check both native refresh and a separately approved 60 Hz case. Do not impose a blanket cap or change simulation clocks.

### 5. Local texture pipeline

The [distance and movement review](MIP_REVIEW.md) preserves all authored levels for the wall and cracked mud 2 pilots in memory. Near-camera sample changes increased under small pans. Keep the originals active. The [ground detail review](GROUND_DETAIL.md) found that the installed config and G0 differ in two terrain controls. Match both controls and preserve the original detail sampling footprint before judging movement. Cretaceous 13 uses a separate mud texture.

1. **Inventory and select.** Tie each relative path to the manifest hash, format, dimensions, levels, region and tag counts, intended use, tiling and review status. The private sheet exercises region-bearing sources and UI at image level only. Keep region data, fonts, masks, particles and sky seams untouched in the game.
2. **Extract losslessly.** On approved private working copies validate all lengths and ranges first. Preserve every tag, unknown byte, descriptor, region, pitch, original mip and plane. Export reversible raw planes plus a lossless review image and metadata. Test channel order, packed bits and separate alpha against synthetic fixtures and in-game references. Never bake the viewer's alpha cutoff into source data.
3. **Prove repacking first.** Require byte-identical unchanged round trips for every supported layout, including all mips. Reject overlaps, truncation, unexpected sentinels and unknown layouts. Re-read independent output and compare hashes. Block resized region textures until pixel versus normalized coordinates, gutters and UV behavior are verified.
4. **Compare conservative 2× variants.** Continue with waifu2x photo 2× on wall and mud only, with a Lanczos control. Pin model hash, code revision, dependencies, device, precision and tile overlap. Wrap-pad tiling inputs and crop the padding. Check a 3×3 repeat. Preserve low-frequency colors, brushwork, scale and silhouettes. Reject invented markings, baked highlights, sharpened noise or seams. Keep alpha separate, protect transparent edge colors and compare mip coverage. Leave originals in use whenever uncertain.
5. **Repack or override.** Prefer an optional native lookup by original hash with immediate original fallback. For a later approved legacy test, use the same path and format in a fresh copy only. Validate dimensions, descriptor and per-level pitch, offsets, alpha planes and total size. Preserve authored lower levels where verified, otherwise test regenerated mips with matched filtering and alpha coverage. Do not silently change level count. Budget roughly 4× base texel storage for 2× per axis. Measure memory, load time, transitions and fallback behavior.
6. **Review and rights.** Compare matched stills and moving views near and far. Record decisions per hash. Keep raw data, derived art and previews private and outside Git. Use independently authored tools. The [Real-ESRGAN code license](https://github.com/xinntao/Real-ESRGAN/blob/master/LICENSE) is BSD-3-Clause. Preserve required notices and disclaimer if redistributed. Verify weights, runtime, dependencies, wrapper version and game rights separately before use or distribution. Record source, version, checksum, terms and attribution for each. Bundle none here. No cloud uploads. Before any heavy batch run the [lane gaming check](../../AGENT_COMMS/LANES.md) and defer while gaming.

### 6. Lighting, post and acceptance

Preserve cell order for [fallback shadow contacts](SHADOW_FALLBACK.md). The traced setup places the 600-unit endpoint 37.5 map units away at 16× scale. Confirm effective scale and the first accepted layer before judging a native shadow comparison. The contact study found no change to final row weights from selecting the highest layer in its synthetic boxes.

The engine already includes a [4×4 shadow sampling path](SHADOW_QUALITY.md). The held [G1 versus Q2 comparison](../../staged/graphics/SHADOW_Q2.md) keeps the original texture tiers. Check edge stability, contact shape, shadow density and frame pacing together before any promotion. Both antialiased paths skip their resolve above a 64-pixel output side.

Match the original palette, black level, sky gradients, fog falloff, terrain blend, shadow opacity and translucent layering first. Keep the neutral wrapper controls. Test a higher-precision intermediate color buffer only after matching the final transfer and checking 16-bit effects. Compare subtle gradient dithering separately for banding. Evaluate shadow edge filtering at the existing extent and opacity without losing contact detail. Keep post off by default, exclude HUD from scene processing and avoid global sharpening, bloom, grading or darkening that changes visibility.

For every proposed improvement repeat the pair in reverse order. Then check both accessible hunts, gallery, menu transitions, dark and bright scenes, camera motion and clean exit. Combine only individually accepted changes, one addition at a time. Retest combined quality, memory, pacing and the lead's stability gates. Document missing evidence. Any downgrade blocks promotion. Retain the last accepted reference, all evidence and the [rollback procedure](../../staged/graphics/README.md).
