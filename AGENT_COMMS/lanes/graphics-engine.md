# Graphics → ENGINE · viewport and projection handoff

## Verified

Static read of the supplied x86 PrimalPrey.exe 1.0.0.1, SHA-256 `4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278`. Addresses are preferred **VAs** in hex. Subtract `00400000` for RVAs. No launch, attachment, executable writes or wrapper changes. Cross-checked against ENGINE's `AGENT_COMMS/lanes/engine-findings.md` on main at `fdb0c83`.

| VA | Observed in the supplied image |
|---|---|
| 00600EC8, 005CF368, 005C5704 | SD3D6Raster type name, complete object locator and virtual table. Despite the class name, initialization pushes IID_IDirect3D7 at 0052AC84 from 005CA348 and calls QueryInterface at 0052ACA2. Device creation at 0052ACDA or 0052AD5C targets object +38. |
| 0052A620, 0052A660 | Table offsets +30 and +38. The first copies three values to +1C/+20/+24. The second submits transforms 1, 2 and 3 through device slot +2C at 0052A67E, 0052A71B and 0052A8B4. Projection begins at object +19C. |
| 0052A8D0, 0052A9D0 | Table +44 takes one rectangle. Table +40 takes two. Rectangles stored at +44 and +54. See 0052A946–0052A998 and 0052AB10–0052AB56 for x/y, right−left, bottom−top, 0 and 1 submitted via device +34. Success paths call raster +38 at 0052A9BC or 0052AB6F. |
| 0052A726–0052A7DD | Compares/caches height, width, angle, far and near at +1DC through +1EC. A cache hit can skip the rebuild but still submit the matrix. |
| 0052A7E9–0052A89F | Height from +50 minus +48, width from +4C minus +44. Dispatch at 0079E0F4 divides height by width. Two tangent operations at 0052A829 and 0052A84E, using π and 1/360. Dispatch at 0079E0FC takes reciprocals. Scalar targets 005BDC60 and 005BDD30, with alternate optimized paths. Result stores at +19C/+1B0, depth at +1C4/+1C8/+1D4. |
| 00422799, 00425160 | Registration sequence passes `cl_fov`, `55`, ID 3A. Separately, the helper reads four values through +88, compares an argument with 55, forwards the lesser for ordinary finite inputs through +6C. Calls at 00425289 and 00425A10 include a literal 55 and a computed value respectively. |
| 0041CBC7, 0041CBEE, 0041CD2A | Layout render code supplies two rectangles, then camera parameters and later restores rectangles. Adjacent diagnostic strings mention changing/restoring viewport. Some logging branches are bypassed. This is evidence for multiple view contexts. |

Interface cross-check against [Direct3D7 definitions and method order](https://github.com/wine-mirror/wine/blob/master/include/d3d.h) and [transform constants](https://github.com/wine-mirror/wine/blob/master/include/d3dtypes.h). The verified code is consistent with Direct3D7 device SetTransform and SetViewport. The static call path does not identify a loaded DLL.

**Two vertex paths need separate treatment.** At 0052AE28 and 0052AE6A, the buffer descriptors specify FVF 0252 (XYZ, normal, diffuse, two texture coordinates) and 02C4 (pretransformed XYZRHW, diffuse, specular, two texture coordinates). CreateVertexBuffer calls at 0052AE3D and 0052AE7F target raster +64 and +68. A projection change alone cannot reposition geometry already supplied in screen coordinates. The helpers at 0052B220 and 0052B270 following viewport submission call device +48 and +B0, consistent with SetLight and LightEnable. Preserve their order.

### Incident cross-check for ENGINE

Used ENGINE's frame base 001AFCB8 and parser table 005C4AE4. Checked the incident dump SHA-256, return at +4, handler at −8 and parser local at −20. The +88 getter at 004DDDA0 copies parser +44/+48/+4C/+50. The call at 0041CAE6 supplies locals −24/−78/−7C/−84. Their saved floats read **55, 55, 1, 1267** respectively. Layout angle −54 also reads 55. Both saved rectangles and the layout rectangle are (0,0,1152,864). The equal-rectangle branch can bypass a temporary camera change. These locals describe the saved state, not a capture of the submitted device matrix.

The parser +6C setter at 004DDBF0 stores all four words. With a raster at parser +4210 it forwards arguments 1, 3 and 4 to virtual +30 at 004DDC23. With the raster table above this yields F, near and far. The parser +74 setter at 004DDC70 copies both rectangles to parser +64/+74 and forwards both through raster +40 at 004DDCEC. The +90 getter at 004DDDF0 reads them back. Keep the separate 64×64 CPU texture pass identified by ENGINE outside any world-view adjustment.

### Projection model

Let `F` be the raster angle in degrees, `A = viewport width / height`, `N = near`, `Z = far`. The arithmetic in this routine reduces to the following, ignoring rounding and the selected math backend.

```text
M11 = cot(F × π / 360)        M22 = cot((F / A) × π / 360)
M33 = Z / (Z − N)             M34 = 1           M43 = −N × M33
```

The engine multiplies the angle by H/W **before** taking the second tangent. A conventional square-pixel conversion would change the reference composition. The [offline verifier](../../staged/graphics/projection.py) checks the build and eight static landmarks, reads the pinned frame when supplied and tests the proposed framing. It reads the executable strictly as data.

```powershell
python -B staged/graphics/projection.py 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe' --dump 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
```

| Viewport | Legacy V if F=55° | Proposed H | Proposed V |
|---|---:|---:|---:|
| 1152×864 | 41.250° | 55.000° | 41.250° |
| 1920×1200 | 34.375° | 63.984° | 41.250° |
| 1920×1080 | 30.938° | 69.528° | 41.250° |
| 3440×1440 | 23.023° | 86.010° | 41.250° |

### Static map geometry for ENGINE

[Hunt mesh notes](../../Docs/graphics/HUNT_MESH.md) give the verified type 16, 18 and 23 offsets and count-based layout for each map hash. Projecting each triangle onto XZ with the raw header step reproduced all 206,344 links across both hunts and the gallery, with no extra links. Type 18 reads X outer, Z inner, then stores row-major. Type 22 consumes a count even with zero length. Type 23 requires count-based bounds checks. Please cross-check the relation between raw Y, spawn coordinates and camera height before adopting this in Native. No shared file changes made.

The [face-level check](../../Docs/graphics/HUNT_FACES.md) found 11 residual geometric omissions by view across 3,456 synthetic hunt poses after merging the two sweeps. A complete scan at +75° pitch confirms the 16:9 example for face 43764. Please verify the actual pitch limits, membership in the conditional lists at +47384/+47388 and whether any separate draw pass covers those faces. No live omission is established.

### Camera override and allocation

[Setup and restore](../../Docs/graphics/HUNT_CAPACITY.md) allocate different counts at equal span. Parser +BC at 004FDE20 can rebuild the lists after an overhead camera change. At span 22 the setup and restore models give 559 and 187 slots. A proposed 32:9 extension reached 203. Please check transition ownership, invalidation of cached list pointers and downstream work-array sizes before considering runtime changes. The stock list peaked at 124 in these synthetic views.

### Map conversion and conditional lists

[Mode and subset trace](../../Docs/graphics/HUNT_SUBSETS.md) qualifies the raw face results. At 0053488C and 005348CB the reviewed loader converts mode 1 and sets map +400C8 to 2. Parser +47268 controls the branches at 0050A2CE and 0050A2DC. Please check the converted cell pairs +30/+34 and +38/+3C against map +400F4 before treating any file-face gap as a draw gap. All code 0x43 records reference the water entry. The conditional +47384 reader has no identified direct caller. The +47388 consumer follows mutable object chains. The offline reader now checks type 15 names and type 23 indices.

### Mode 2 group ordering

The [group trace](../../Docs/graphics/HUNT_GROUPS.md) follows 00538921 into 00537390. Both passes compare the same group marker at +18 against the current cell index. Base-layer groups therefore take precedence over duplicates in the later pass. The parser's final +30/+34 and +38/+3C pairs correspond to converted record +10/+14 and +18/+1C. The input totals are upper bounds before the shared filter. Do not substitute texture indices for group IDs.

### Mode 2 coverage and queue handoff

The [offline replay](../../Docs/graphics/HUNT_CONVERSION.md) predicts 17,736 groups per hunt. Face 43764 belongs to group 17726, already selected, and code 2 fails the pass's bit-zero test. Prioritize the three 32:9 cases at grid XZ (8.25, 56.75) with pitch/yaw −75°/45°, −60°/45° and −75°/225°. Check reachability and group membership if a trial is approved. All three extended lists fit 187 slots individually. Other 32:9 poses still exceed that limit.

The frame resets counters at 0050A2BC. The object traversal can append to both +4728C and +47290 after terrain. Check total occupancy, signed starting vertices at record +8 and batch-local index counts through both consumers. Keep the original view if evidence is missing.

### Mixed object and terrain queues

The [shared queue replay](../../Docs/graphics/HUNT_SHARED.md) checks both consumers independently. At the modeled 32:9 all-expanded peak, 24,840 queue records remain but the signed +47358 base allows only 2,995 further consecutive triangles. Indexed object tags 2 and 3 can also use +47358. At the next approved observation, record producer counts before and after object traversal, post-sort batch lengths, actual source allocations and capacity fields across camera transitions. All reviewed routes request 65,536 words at +71DC. A larger queue leaves the signed limit unchanged.

Include the calls at 0050A2EA and 0050A2F1 before sorting. For indexed tags 1, 6 and 0x47, compare record +2 with the resolved vertex counts 4, 4 and 3. The reviewed append sites did not establish how +2 is populated.

### Split-quad observation

The [count audit](../../Docs/graphics/HUNT_PLACEMENTS.md) found no direct +2 write in any of the three append sequences. The terrain control writes +2 and the two reviewed sort routines move whole records. For a future approved comparison, record the count after append, after sort and before submission. A fraction strictly between zero and one can produce two records sharing a +4734C source. Check both, including a batch boundary between halves. The type 13 bound of 640 direct quad records per hunt excludes the separate object route and 0x47.

### Shadow observation

The [shadow study](../../Docs/graphics/HUNT_SHADOWS.md) traces 56 descriptor visits, a 483-triangle limit per fresh build and three requested texture sizes. In any future approved observation, compare +47350 and +4732C before and after emission at 0050AC19–0050B143 with the sum of active referenced +30 counts. Expect three source vertices and one indexed record per triangle. Preserve repeated +94 references. Check +4723C between builds for overlapping receivers and across the conditional +1BC reset at 0050B501. A marker set before plane rejection may affect a later build if it persists. Keep the existing tiers and view until observed counts, coverage and quality agree.

### Receiver lifetime and cache timing

The [receiver study](../../Docs/graphics/HUNT_RECEIVERS.md) confirms that +190 and +194 clear the mode 2 markers before marking. The +1C0 path clears them before returning from a scan that reached the mark. The +264 shadow scan cleans up a different set. For a future approved observation, compare +4723C immediately before and after successive +264 calls. Record any intervening clear, descriptor kind and age, +214 and slot +30. The saved age thresholds are zero ticks for kind zero and 100 for nonzero kinds. Equality retains a slot. Separate cached visits and linked descriptors from new builds. Avoid a global reset or any reduction in reserved geometry based on the overlap model.

### Settings and shadow resolution

The [settings trace](../../Docs/graphics/SHADOW_QUALITY.md) links actors to parser +4288 and kind zero, statics to +4284 and kind one. Tree reaches +428C with no direct reader identified yet. Quality reaches +427C and selects CTexRen, CTex2XAARen or CTex4XAARen. Both AA paths return before resolve above 64 on either output axis. Preserve the original tier sizes. The incident uses gfx_landpop 18 via graphics +2C and setup +4, consistent with span 22. For an approved observation, verify these fields after any optional configuration handler and record the active renderer, tier and refresh count alongside frame timing.

### Weather and shadow fill

The [lighting trace](../../Docs/graphics/SHADOW_LIGHT.md) links getter +154 to the record at parser +254. Its +10 scalar feeds the shadow fill at 00512AC3. Capture that scalar at refresh, the active writer if known, the factor passed at 0051319A and the slot side in any future approved observation. Keep cached emission separate. A scalar of 0.25 gives fill 191 in the model, while other weather fields still vary. Compare equivalent rows before attributing any density change to Q2.

### Shadow transform and terrain contact

The [projection diagnostic](../../Docs/graphics/SHADOW_PROJECTION.md) separates caster bounds +194/+1A0 from receiver bounds +17C/+188. The saved vector has zero X. For the 360000 caller this skips grid continuation at 00511179. A miss can still take the separate endpoint route through 004DEBE0. Compare the +20/+24 first-layer list with the raw hunt witness, face 1356 at cell 1200 and absent at 1136. Preserve signed intersection parameters and distinguish the two paths when checking the first +210 record. Hold origin-relative fitting as an offline comparison until world input precision is known.

### Shadow endpoint scale and order

The [fallback comparison](../../Docs/graphics/SHADOW_FALLBACK.md) connects the +A4 multiplier in the mode 2 vertex loop with the +260 endpoint. At scale 16, hunt target 7342 moves from the unit-scale probe's cell 1476 to cell 3716 and selects face 33672. Preserve first-layer order and clear the +210 collection per corner. For gallery target 2295 check the ±0.001 edge fractions at 004DEF02 and 004DEF0F. The direct scan at 00510454 and 00510461 uses ±1e−9. Do not combine those predicates. A higher face changes contact Y in 358 probes per hunt, but all eight-corner row factors matched in this sample.

### Direct shadow cases and material sampling

The [direct scan](../../Docs/graphics/SHADOW_DIRECT.md) found that replacing ±1e−9 with ±0.001 on diagonal edges can change the receiver list at hunt face 24863 and the 64-side table length at face 28631. Keep the unpadded XYZ check separate from the endpoint test. Gallery face 2 exercises a one-float-step height miss on face 237 in the model.

The [mip review](../../Docs/graphics/MIP_REVIEW.md) keeps all seven source levels for wall_sides and cracked_mud2. The latter is a later layer in Cretaceous 24. Keep Cretaceous 13's cracked_mud independent. Preserve texture +524 and check the detail pass before considering a native magnification override. Both pilots remain private, offline and held.

### Mode 2 terrain materials

[Ground detail](../../Docs/graphics/GROUND_DETAIL.md) traces two separate controls. Parser +42A0 gates the later cell list. Parser +4270 and capability checks gate a chained detail texture. For type 0x37 with bit 0x40 clear, retain two UV sets, multiply unwrapped corners by the material repeats before interpolation and preserve vertex alpha through 004FE9D0. Both held pilots reference the same 64² detail texture at 36 repeats per axis. Keep that footprint independent of base image upgrades. No shared renderer change requested.

### Placement shading and numeric parity

The [terrain shading study](../../Docs/graphics/TERRAIN_SHADE.md) traces a cell search, strict 3D distance filter and finite-segment falloff. Retain all three. Use +472D8 indexed by the primary choice. At the synthetic radius of 120, hunt face 15274 corner 1 changes the weight-128 color factor when using ordinary square root for the falloff. This is a reproducible CPU comparison. Actual placement radii and rendered differences remain open.

### Model radii and a strict distance boundary

The [model study](../../Docs/graphics/TERRAIN_MODELS.md) ties terrain shading to frame-zero file Z after the loader's (−Y, Z, X) transform. Use zero as the initial maximum for group mask 0x02. Divide parser scale by the Normal group's shared edge length. Preserve the double 1/255 constant and strict comparison. In the single-source hunt probes, sabal size 252 on face 13015 corner 1 gave vertex byte 250 using EVE's list distance versus 255 for the square-root control. Verify the actual instance table and placement before treating this as a visible difference.

## Not verified

The table models the saved 55° input. No direct dataflow from the registration to the active hunt view has been demonstrated. Upstream compensation, effective device viewport, CPU clipping/culling, transformed vertices, pointer mapping and final displayed angles remain unknown. An output-only rescale cannot produce additional world content. No patch is approved or applied.

## Assumptions

### Requested ENGINE cross-check

The [hunt visibility trace](../../Docs/graphics/HUNT_VISIBILITY.md) now connects parser +48 to grid selection at 004F9B90 and tracks both buffers in 004FEB90. The CPU offsets use F+28 without an aspect term. Intermediate batches draw +68 after processing +64. The final batch processes the buffers but passes +64 to the draw. Please cross-check these distinctions and identify any independent sprite visibility or HUD hit-test path. Keep the 64×64 texture pass separate. Return findings through the lane files. No focus work is requested.

The [discrete model](../../Docs/graphics/HUNT_SAMPLING.md) uses the dump's selected 005BA890 direction lookup and 005BDC00 conversion. On 16:9, simply widening the angle dropped reference cells in 87/96 synthetic cases at span 40. Preserve the old list and reuse its eligibility tests for additions.

The [setup trace](../../Docs/graphics/HUNT_SETUP.md) gives a second case with span 22 and spacing 256. Check whether 004812F8's scale and 004803A9's default survive to selection. Compare parser +A4, +9C, +4218 and +4228 with the active camera. In the level model the 16:9 losses all fall outside the original clipped slice. At 3440×1440, check cell (35,37) for a synthetic camera at (32.25,32.75), yaw 345°. The original list misses that part of the wider slice. No live omission is established.

The [tilted camera diagnostic](../../Docs/graphics/HUNT_PITCH.md) links two callers to 00405922 and parser slots +64, +68 and +98. Please cross-check any use of +70, which also writes raster position, and any raster scale changes via +34. A 45° camera can see a point in a column skipped by both grid sweeps at 16:9. The point lies 4.3 grid steps above the camera. We need actual camera limits and vertical bounds before using this as a runtime criterion.

### Reversible world-view proposal for Home Lab AI

The CPU list selection occurs before BeginScene. Treat a wrapper-only matrix change as insufficient for promotion. A wider route needs matching CPU coverage and processed-vertex provenance as described in the hunt visibility trace.

1. Keep G0–G5 unchanged. Start with a future **observation-only** build in a disposable trial. Preserve the x86 wrapper chain and hashes. Obtain matched 4:3 menu, layout, gallery and hunt records of viewport, render target, transforms, pass order and vertex format. Confirm the perspective matrix against the above model. Do not rely on a single angle or caller address for pass selection.
2. Require a genuine wider **world** viewport and validated pass boundaries before enabling any correction. If the engine only offers a 4:3 surface, keep proportional bars until ENGINE supports a wider surface. Avoid global hex edits to 55, π or the shared math helpers. A horizontal FOV edit alone would also alter vertical framing.
3. In a proposed opt-in Direct3D7 wrapper path, take a **copy** of the incoming main-world projection at submission. For a matched 4:3 reference with the same camera state, set `M11 = ref.M11 × (4/3) / A`, `M22 = ref.M22`. Derive the reference independently per camera state, including dynamic F, only once the formula is confirmed. Leave all depth terms intact. Never compound changes on resubmission. Keep original engine state and getter semantics. Restore on pass/target change, device recreation and viewport reset.
4. Bypass 4:3, unsupported or ambiguous states, offscreen targets, overlays and non-world cameras. Keep menus and HUD in a centered 4:3 logical canvas with inverse pointer mapping. Match CPU frusta and any projected sprites to the same projection before acceptance. If pass separation or culling is incomplete, retain the original reference for the whole session.
5. Only after approval, Clint uses a separate Play-Test graphics route. Compare 4:3 identity first, then the same stationary world view at 16:10, 16:9 and ultrawide. Align center landmarks at equal output height. Check top/bottom content, side visibility, tree pop, shadows, fog, overlays, input, gallery transitions and frame pacing. Reject any downgrade. Roll back by disabling the separate route and using a new pinned G0 trial. Never modify the installed image.
