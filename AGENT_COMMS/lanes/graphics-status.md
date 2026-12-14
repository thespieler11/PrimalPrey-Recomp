# Graphics lane log

## Verified

- 2026-12-13 · Started clean at `612a487` on `lane/graphics`. Read the five lane documents. Gaming check returned `NOT_GAMING`. Work is limited to lightweight offline checks and staging.
- Compared the legacy and incident game config, wrapper and trophy hashes. All three match. Both request fullscreen. The installed game config differs from the incident. Local DDraw.dll and D3DImm.dll report 4.7.1.3000 and match the manifest. Recorded the [shared wording and launcher proposal](graphics-proposals.md).
- 2026-12-13 · Staged [G0–G5](../../staged/graphics/README.md) and the [Play-Test card](../../staged/graphics/PLAY_TEST.md). Independent byte substitutions matched all six generated hash pairs. Changed lines versus incident were 0, 1, 6, 2, 2 and 2 respectively. In-memory negative checks rejected drift in each input, an unknown ID and an unexpected VSync edit.
- Read-only STX metadata scan found 307 of 307 layouts consistent through the last mip boundary. 72 have regions. No textures decoded or exported. No application, launch, heavy job or change to shared inputs.
- 2026-12-13 · Completed the [remaster plan](../../Docs/graphics/REMASTER_PLAN.md). Five offline tests passed, including synthetic STX cases with invalid offsets, an invalid sentinel, trailing bytes and truncation. Checked the 4:3 FOV identity, both example viewport fits and local document links.
- Follow-up · [STX converter](../../Tools/stx/README.md) matched 307/307 files across 765 PNGs and four formats. Three synthetic codec tests passed. Verified external preview references against the manifest for 210 color and 52 alpha inputs.
- Follow-up · Both Windows Vulkan builds completed on GPU 0, RTX 5090, with `NOT_GAMING` before each invocation. [Private sheet and review](../../Docs/graphics/samples/README.md) cover eight waifu2x results, a separate Real-ESRGAN mud test, tile seams and authored mip differences. No image promoted.
- Follow-up · Read ENGINE on main at `fdb0c83` and checked the pinned frame for saved 55, 55, 1, 1267 values and 1152×864 rectangles. [Graphics → ENGINE](graphics-engine.md) traces parser forwarding, raster projection and viewport calls and proposes a reversible world-only change. Offline center-framing checks passed at five viewport sizes. No launch or deployment.
- Overnight · Started on `a217683`, already containing main `b942209`. Gaming check returned `NOT_GAMING`. [Hunt visibility](../../Docs/graphics/HUNT_VISIBILITY.md) traces the CPU selection and the two draw-buffer arguments. Six offline tests passed including 1,152 modeled coverage comparisons. Created the local diagnostic `Docs/graphics/samples/hunt-grid.png`. No game, Unity, live capture or configuration change.
- Overnight · [Discrete sampling](../../Docs/graphics/HUNT_SAMPLING.md) uses the recorded direction table and conversion dispatch on synthetic grids. The 16:9 angle-only sweep dropped cells in 87 of 96 views. The ordered union retained all original entries. Five sampling tests passed. Local diagnostic `Docs/graphics/samples/hunt-cells.png` shows one matched comparison. No gameplay inference.

- Overnight · [Setup and depth](../../Docs/graphics/HUNT_SETUP.md) traces the scale setter and default span. Both hunt headers imply spacing 256 on this path. At span 22 none of the 75/96 modeled 16:9 losses touched the original level slice. The wider 3440×1440 slice needed an extra cell in one view. ENGINE has the position and yaw for cross-check. No deployment.

- Overnight · Repeated the level-camera check at eight edge and corner positions. The old list missed part of the wider slice in 3/192 modeled 3440×1440 cases. The ordered union missed none. Reproduce with `hunt_setup.py` and `--edges`.

- Overnight · Started at `5e805b1` with main `b942209` already included and the lock at `NOT_GAMING`. [Camera pitch](../../Docs/graphics/HUNT_PITCH.md) traces two camera callers and the rotation path. At 45° pitch the combined 16:9 sweeps missed a column in 18/96 central poses when height was unrestricted. All 11,232 comparisons with a ±1 cell height interval covered the target. Seven new tests passed. Bright local diagnostic at `Docs/graphics/samples/hunt-pitch.png`. No game launch or deployment.

- Overnight · [Read-only SMAP geometry](../../Docs/graphics/HUNT_MESH.md) reproduces the cell membership of all 95,401 triangle records across three maps. Every one of 206,344 links matched, with no extras. Both hunts agree on vertex data, triangle indices and cell lists. Four new synthetic tests passed. Shared layout notes sent through the ENGINE handoff. No map data exported.

- Overnight · [Triangle clipping](../../Docs/graphics/HUNT_FACES.md) tested 3,456 synthetic views over measured map geometry. Combined sweeps left 11 views with a geometric omission, all at absolute pitch ≥60°. A full scan of 36,979 linked triangles confirmed one omission at +75° in 16:9. Appending nine columns covered that pose. Five new tests passed. No runtime fix or config change.

- Overnight · Started at `a34da0b` with main `b942209` already included. Lock reported `NOT_GAMING`. [Grid capacity](../../Docs/graphics/HUNT_CAPACITY.md) identifies a 187-slot restore path versus 559 at setup for span 22. Rejected 258/1,152 proposed 32:9 extensions on the smaller budget. Six new tests passed. No stock overflow or runtime fix claimed.

- Overnight · [Map conversion and subsets](../../Docs/graphics/HUNT_SUBSETS.md) verifies 219,103 layer indices, including the water association on all 14,545 code 0x43 faces. The mode 2 path uses separate converted arrays. Mode 1 height comparisons leave 173 cells per hunt without local 0x07 data. No live flags or object links inferred. All 54 tests passed and the full mesh and 16:9 witness checks repeated successfully. No deployment.

- Overnight · [Mode 2 ordering](../../Docs/graphics/HUNT_GROUPS.md) traces shared per-cell duplicate suppression across first and later layers. Each hunt has 94,337 first-layer and 139,264 later-layer cell references before filtering. Four new tests passed. Actual group assignments and submission counts remain open.

- Overnight · [Mode 2 conversion and budgets](../../Docs/graphics/HUNT_CONVERSION.md) assigned all 105,657 layers per hunt and 7,789 in the gallery once each in the offline model. Across 3,456 wider poses, three combined-sweep gaps survived group and flag checks, all at 32:9. Face 43764 was already grouped into the 16:9 selection. Terrain alone stayed within the signed vertex-base range. Object writers also use both queues. 66 graphics and 3 STX tests passed. No capture or application.

- Overnight · [Shared queue replay](../../Docs/graphics/HUNT_SHARED.md) cross-checked the peak terrain poses and traced object tags, batch resets and camera allocation tiers. The 32:9 all-expanded case leaves space for 2,995 more consecutive triangles by signed offset. Actual object demand and the declarations for three later tags remain unknown. All 78 graphics and 3 STX tests passed. No capture or deployment.

- Overnight · [Count audit and split placements](../../Docs/graphics/HUNT_PLACEMENTS.md) checked three late append paths against terrain and found no direct vertex-count write for those tags. Both hunt maps allow up to 320 direct sources from type 13. The 32:9 terrain plus 640 expanded quad stress case used 27,624 index words. Separate objects and 0x47 remain outside the estimate. All 87 graphics and 3 STX tests passed. No capture or deployment.

- Overnight · [Shadow tiers and geometry](../../Docs/graphics/HUNT_SHADOWS.md) traced the three shadow texture requests, refresh routes, conditional marker reset and 483-triangle ceiling per fresh build. The synthetic 56-visit single-cell stress exceeded signed source capacity in 26 of 1,152 poses at 32:9. All 26 also exceeded the restore grid. The other three aspects had zero exceedances in this stress case. Passed 93 graphics and 3 STX tests. No game launch, capture, profile change or deployment.

- Overnight · [Receiver lifetime](../../Docs/graphics/HUNT_RECEIVERS.md) checked the remaining mode 2 clear callers and replayed 36,224 directed neighbor pairs. With carried markers a nonempty second selection became empty for 175 pairs in each hunt and 574 in the gallery. These are synthetic probes. The dump records zero bypass and padding and age thresholds of zero and 100 ticks. Passed 102 graphics and 3 STX tests. No launch, capture or deployment. Started tracing the setup inputs at +70 and +74 to the graphics options.

- Overnight · [Shadow settings](../../Docs/graphics/SHADOW_QUALITY.md) linked the four controls to parser fields and gfx_landpop to setup +4. The [held Q2 comparison](../../staged/graphics/SHADOW_Q2.md) changes one G1 config byte and preserves the wrapper hash. AA resolves skip outputs above 64 pixels on either axis. A full sweep would clear 229,376 intermediate bytes for G1 and 917,504 for Q2. Passed 110 graphics and 3 STX tests. No launch, capture, deployment or visual claim. Began tracing the +264 intensity value and the accessor for the record at +254.

- Overnight · [Weather and shadow fill](../../Docs/graphics/SHADOW_LIGHT.md) traced parser +264, modeled 525,600 clock samples and checked the saved math dispatch for row weights. The constant branch spans 08:39–16:21 on every modeled day. At fill 191 and maximum scale, Q2 adds possible lookup words on 8/14, 18/30 and 36/62 interior rows for sides 16, 32 and 64. The held trial now checks lighting conditions. Passed 124 graphics and 3 STX tests. Local diagnostic only at `Docs/graphics/samples/shadow-light.png`. No game, profile application or promotion.

- Overnight · [Shadow projection](../../Docs/graphics/SHADOW_PROJECTION.md) checked 1,505 animal frames at two orientations and two light directions. In the incident-direction flat-plane model, 13 versus 774 frames had no extra Q2 values at side 64. The starting cell omitted 2,657 of 36,399 synthetic centroid targets in each hunt. Of those, 779 had other geometric intersections in that cell. Traced the conditional endpoint Y output and kept the Q2 card held. Passed 143 graphics and 3 STX tests. No launch, capture or deployment. Began the fallback comparison at hunt face 7342 and endpoint cell 1476.

## Not verified

No runtime presentation, graphics quality, stability, timing or crash fix is established.

## Assumptions

Phase 1 remains first. Only the lead integrates changes after Clint approves. Only Clint runs Play-Test. Continue the offline projection cross-check with ENGINE. Before any wrapper trial, require confirmation of CPU culling and pass boundaries. G0 versus G1 remains the first separate graphics comparison after clearance.
