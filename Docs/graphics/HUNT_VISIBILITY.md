# Hunt visibility and widescreen

## Verified

**Keep the world projection and CPU selection together.** The hunt path builds grid lists before the device begins the scene. One batch also transforms world vertices into a screen-space buffer before drawing. A projection-only change cannot add an omitted cell. Classifying every screen-space draw as HUD would misclassify some processed geometry.

This is a read-only analysis of the build pinned in the [ENGINE handoff](../../AGENT_COMMS/lanes/graphics-engine.md), using its parser and raster tables. Addresses below are preferred VAs in hex, image base 00400000. Object offsets and FVF codes are hex. Angles are degrees. No execution of the target, deployment, API interception or new crash attribution.

### Dispatch and selection

| Site | Evidence |
|---|---|
| 0041CC1D, 0041CC31 | Layout calls parser slots +48 then +50. For enabled state 2, 004DD853 and 004DD8D3 jump to 00509D30 and 0050A280 respectively. |
| 00509D33, 00509D44 | First call is 004F9B90. The following device call is +14, consistent with BeginScene. The +54 parser route subsequently reaches device +18 at 0050A27C. |
| 004F9BA2–004F9C9E | Reads spacing +9C, dimensions +90/+94, mask +471F4, heading-like value +30, camera parameter +44, X/Z relative to the map offset, and integer span +4218. The camera origin is clamped to map extents. |
| 004F9CA0–004F9E8E | Adds 28 to +44, halves it, then multiplies by π/180 and π/360. The paired lookup at 0079E084 is used on the heading and four offsets. The forward radius is spacing × span / 2. A rear point uses twice the spacing. |
| 004F9E95, 004FA18C, 004FA471 | Three interpolated sweeps proceed from center to inner endpoints, inner to outer endpoints and outer to rear. The loops use distance-based stepping including 0.5 and 0.75 spacing factors. The diagnostic below models the outer polygon only. |
| 004FA039–004FA120 | Converts a pair of grid coordinates, tests bounds, builds the row-major index, checks a byte mask, appends the low word to the principal list, optionally to two subsets, then marks the cell. Matching append sequences occur around 004FA373 and 004FA658. |
| 004F3530–004F3591 | The allocator computes a common count from span plus four, squared and scaled by two constants (approximately π and 0.263158), then calls the imported ceil. Each of the three lists is allocated two bytes per entry. A wider view must budget for all lists and dependent work. |

The two outer offsets are ±(F + 28)/2. The inner offsets are half of those. At the saved F of 55°, these are ±41.5° and ±20.75°. There is **no viewport aspect factor in the reviewed offset calculation**. The actual position and heading, spacing, grid dimensions and lists are not in the saved camera locals.

| Parser list / count | Selection condition after bounds and deduplication | Consumers in this build |
|---|---|---|
| +47380 / +47394 | Every selected cell | 004FAF6D and 004FBFDD on the two conditional branches at 0050A2CE/DC. 004FD519 also counts down over it, resolving a 64-byte record from +47288. |
| +47384 / +47398 | Nonzero byte at cell record +18 | Reader at 004FC93C and 004FC962. No direct caller to 004FC930 identified. See [mode-specific eligibility](HUNT_SUBSETS.md). |
| +47388 / +4739C | Nonzero entry at parser +71F0 indexed by cell | 00509C65–00509D1B resolves cells and conditionally calls 00501660. |

### Vertex buffer provenance

Checked against the installed Windows SDK 10.0.26100.0, `um/d3d.h` lines 738–775 and 1449–1459, `um/d3dtypes.h` lines 1938–1941 and 1972–1991. The x86 offsets below refer to different COM interfaces.

- 0050A306 calls 004FEB90. The function loads raster +64 into ESI and +68 into EDI, saving them in stack locals +38 and +34. The descriptors are FVF 0252 (XYZ) and 02C4 (XYZRHW). It locks the first buffer. The comparison at 004FEC3E uses a batch limit of 1450 vertices.
- On the zero branch of parser word +49A6, the intermediate path unlocks ESI at 004FED31, then calls EDI's vertex-buffer +14 at 004FED4E with ESI as source. The 0405 flags request transformation, clipping and lighting. At 004FED6D it pushes **EDI** for device +80, DrawIndexedPrimitiveVB. This is a processed output of world-coordinate input.
- The final path reloads both pointers at 00500BD6/DA, unlocks ESI at 00500BE1 and issues the same ProcessVertices operation at 00500CDA. At 00500CF9 it pushes **ESI** for the draw at 00500CFD. Do not silently normalize the two paths. Their observed runtime frequency, device state and intent are open.
- The other +49A6 branch uses device +68, DrawIndexedPrimitive with 0142 at 004FEDB4 and 00500D34. Follow-on calls include an indexed 0252/0142 choice at 00500DE3 and 0152 triangle strips at 0050C38D and 0050C8C2. A primitive type or format by itself does not identify a UI layer.

### Offline diagnostic

See the [discrete sampling follow-up](HUNT_SAMPLING.md) for a separate test of the original stepping pattern. It shows why enlarging the angle alone can lose existing cells even when a larger polygon covers them.

Run each tool from the lane root after the prescribed gaming check. The first verifies build-specific evidence before running the geometry comparison. Tests require no assets. The optional chart uses the existing local [Pillow dependency](../../Tools/stx/requirements.txt) and creates a new file only.

```powershell
python -B staged/graphics/hunt_view.py 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
python -B staged/graphics/test_hunt_view.py -v
$env:PYTHONPATH = 'Tools/stx/out/deps'
python -B staged/graphics/plot_hunt_view.py
```

The bright local diagnostic is `Docs/graphics/samples/hunt-grid.png`. No game image or asset is embedded. The table compares the full proposed Hor+ view to the outer bearings. Reserve is per side. The final column measures the cost of **restoring all 14° of margin**, including on displays that still have a positive reserve.

| Viewport | New half-angle | Original outer bearing minus half-angle | Additional modeled cells |
|---|---:|---:|---:|
| 1152×864 | 27.500° | +14.000° | 0 |
| 1920×1200 | 31.992° | +9.508° | 33–34 |
| 1920×1080 | 34.764° | +6.736° | 40–57 |
| 2560×1080 | 42.783° | −1.283° | 117–124 |
| 3440×1440 | 43.005° | −1.505° | 120–124 |
| 5120×1440 | 54.232° | −12.732° | 205–212 |

Model inputs are a 128×128 synthetic grid, span 40, camera at (64.5,64.5), 24 headings. The calculated angular crossover is aspect 2.26606 at F=55°. This number changes with F. Conservative closed-cell polygon intersection was also tested for 1,152 combinations of angles, aspects, positions and headings. Every modeled original set was retained. The model refuses unrepresentable indices and rejects a candidate on insufficient capacity.

## Not verified

No observed missing terrain, performance impact or actual grid counts. The sweep model omits the engine's discrete sampling, register precision, conversion mode, per-object tests, pitch and actual map boundaries. It cannot prove visibility from a positive margin or predict exact missing cells from a negative one. The final ESI draw is a static distinction, with no demonstrated defect. No gameplay or crash diagnosis is implied.

## Assumptions

### Integration proposal · keep disabled

1. Preserve the entire 4:3 path. For a future approved observation pass, record view ID, target, viewport, transform sequence, source and destination identities for ProcessVertices, draw buffer and FVF, and the three grid counts. Distinguish the offscreen texture pass already identified by ENGINE. Preserve the wrapper pair and all game settings.
2. Run any world correction before CPU selection and vertex processing. Keep the reference grid order and points. Compute the extra lateral arc from the new half-angle plus the existing 14° margin, split long arcs and merge only newly covered cells. Re-evaluate both subset predicates. The offline append helper tests membership and capacity only. Engine-specific sorting, fade and transparency order must be verified independently.
3. Preflight list capacity, index width and downstream budgets for the complete frame. Never truncate old cells, reduce density or shorten the viewing distance. If any invariant fails, use the unchanged proportional 4:3 route for the whole trial. Keep UI, gallery and unknown passes on reference behavior.
4. Compare equal-height center framing, side visibility, tree density, moving foliage, angular transitions and matched menu/HUD hit tests in a future approved offscreen trial. Clear 4:3 and 16:9 before ultrawide. Withdraw by disabling the experimental route and selecting a fresh G0 reference. No executable or wrapper patch is supplied.
