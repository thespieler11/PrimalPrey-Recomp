# Shadow projection, orientation and terrain contacts

## Verified

**Match actor orientation as well as light direction for a future G1/Q2 comparison.** In the flat-ground model, turning the same T. rex frame by 90° changed the number of interior rows with additional possible Q2 values from 16 to zero at side 64. Keep [Q2](../../staged/graphics/SHADOW_Q2.md) held. A row with the same number of values can still sample an edge differently.

### From the light record to the shadow matrix

The [offline projection tool](../../staged/graphics/shadow_projection.py) checks the pinned image, saved graphics dispatch and the combined digest of 11 animated animal files. Addresses below are preferred x86 VAs in the [reviewed build](../../AGENT_COMMS/lanes/graphics-engine.md). The read-only SSMO frame reader follows [Native/assets.hpp](../../Native/assets.hpp). It reduces each vertex array to three spans. No game data is copied into Git.

| Code | Observation |
|---|---|
| 004DFF5B–004DFFC6 | Scans the pointer list at +250 up to count +24C for the first record with dword +14 and byte +8 both equal to 1. Copies +1C/+20/+24 to 005FCE08 onward. The image holds approximately (0.5773502, 0.5773502, 0.5773502). The incident holds (0, 0.70710683, −0.70710683). |
| 0050AB66–0050ABA3 | Passes the copied global vector to parser +25C. |
| 00512E7C–00513087 | Builds eight caster corners at +1AC from bounds +194/+1A0. Each +260 call receives a corner, the vector, 360000 and the descriptor. Successful calls contribute the first record's +14/+18/+1C to separate receiver bounds +17C/+188. Without a success the branch skips +268. |
| 005115E0–00511704 | +268 fits a view with eye at descriptor position minus 256 times the vector. For vector L, a = asin(Ly), b = asin(clamp(Lx / lookupCos(a), −1, 1)). The angles depend on X and Y. The eye also depends on Z. Row vectors use T(−eye) Ry(b) Rx(−a). |
| 0051170A–0051190F | Transform the caster corners and take extrema. Compose view times (translation by negative minima times scale). X and Y use reciprocal spans. Z uses 1 / (2 maxZ − minZ). The multiplier at 005FD554 is 2 in both inputs. |
| 00511915–00511A74 | Plane coefficients at +11C use columns W−X, W+X, W+Y, W−Y, W+Z, W−Z. The matrix goes to +DC. The [row factor](SHADOW_LIGHT.md) then uses the largest Y coordinate of the transformed **receiver box**, clamped to [0, 1]. |

### Flat receiver experiment

Use measured frame extents, model Z as height per [the native viewer](../../Native/render.hpp), horizontal model X and Y as world X and Z, then swap their spans for a quarter turn. Center each box horizontally at the origin and place its lower Y at zero. Intersect all eight corner lines with an infinite horizontal plane at that height. Signed line parameters are allowed. Keep the axis-aligned enclosure of those hits. The fill byte is fixed at 191 for both directions.

Each row below covers the same 1,505 frames. Each side column counts **frames with zero interior rows offering more distinct lookup values at Q2**. The values reflect binary sample coverage possibilities, independent of whether any edge crosses those rows.

| Direction | Turn | Factor range | Side 16 | Side 32 | Side 64 |
|---|---:|---:|---:|---:|---:|
| Image | 0° | 1 | 0 | 0 | 0 |
| Image | 90° | 1 | 0 | 0 | 0 |
| Incident | 0° | 0.36909–0.89452 | 48 | 26 | 13 |
| Incident | 90° | 0.17307–0.93335 | 1,189 | 1,055 | 774 |

For the incident direction, the rotated Y coordinate is proportional to Y−Z before translation. At ground level the smallest hit Z comes from a lower corner. The ratio of world Z span to the sum of Z span and height therefore gives the exact-arithmetic factor. Across 3,010 cases the largest absolute difference from the reconstruction was 0.00005737. For T. rex frame zero the modeled factors are 0.68993 and 0.29215.

### Coordinate precision

Translate origin, caster and receiver together by (768, 128, 768) without changing which points hit. Count changes in the integer table length floor(64 × factor) from the unshifted case for each method. The original path models single-precision products and the distinct addition orders at 005BB840, 005BCAD0 and 005BB250. The alternative fits in local coordinates and retains a double-precision world bias and accumulated point sum.

| Arithmetic and coordinates | Image direction, changed / 3,010 | Incident direction, changed / 3,010 |
|---|---:|---:|
| Original, rounded world inputs | 18 | 1 |
| Local fit, rounded world inputs | 14 | 0 |
| Local fit, full precision through translation | 0 | 0 |

The local fit cannot recover detail already lost to world-coordinate rounding. Preserve local inputs for a future native comparison. No renderer change is proposed on this evidence alone.

### Starting cell and conditional fallback

The [cell diagnostic](../../staged/graphics/shadow_cells.py) checks an independent condition for reaching a particular triangle. At 00510EEB–0051102F mode 2 reads the starting cell's +20/+24 list. The plane intersection uses a signed parameter, tests the squared distance against 360000 and calls 005101F0 before recording a result. At 00511035–00511185 an absolute X component below 1e−9 sets the accumulated value to 360000. Equality skips the next grid iteration for this caller. The saved direction meets this condition.

Without success, 0051118B–0051125D computes a separate endpoint from the original corner and the horizontal direction length. At 00511528–005115AF the mode 2 fallback tests XZ using 004DEBE0, which computes plane Y for a nonzero Y normal and can return it via the supplied pointer. For the incident direction the ideal horizontal displacement is −600 along Z.

Use one centroid per linked file triangle with center inside the map, excluding vertical and line-parallel faces. At zero offset all 36,399 eligible targets in each hunt and 6,220 in the gallery were listed. Start a synthetic line 5.331958 units above each centroid and the same distance back along Z, using the first T. rex frame height as a fixed probe. For targets absent at the start, classify the endpoint **if reached**. Cell indices truncate toward zero before the grid bounds test.

| Map | Listed at start | Absent at start | Endpoint outside grid | Empty endpoint | Other faces only |
|---|---:|---:|---:|---:|---:|
| Each hunt | 33,742 | 2,657 | 1,419 | 148 | 1,090 |
| Gallery | 360 | 5,860 | 5,860 | 0 | 0 |

Hunt file face 1356 belongs to centroid cell 1200 and is absent from start cell 1136. Both hunts have the same [raw geometry](HUNT_MESH.md). The gallery uses a smaller grid step. This is a membership check. A different face can satisfy the original scan, and fallback work is conditional.

An independent triangle check keeps X and Y+Z fixed along each signed line. It solves for barycentric coordinates in those two dimensions and requires squared travel below 360000. Of the 2,657 absent targets per hunt, **779 have at least one other geometric intersection** in the starting list. For target 1356, face 13322 intersects at a Y offset of +0.68035 while the target lies at −5.33196. A separate cross-product calculation gave the same histogram.

| Other intersections in starting list | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---:|---:|---:|---:|---:|---:|
| Each hunt | 1,878 | 183 | 573 | 22 | 0 | 1 |
| Gallery | 3,138 | 2,298 | 360 | 61 | 3 | 0 |

Hunt target 7342 has no such alternative in cell 3844. Conditional endpoint cell 1476 contains 18 file faces at unit scale. The [fallback comparison](SHADOW_FALLBACK.md) checks XZ containment and plane height there and in cell 3716 at the traced constructor scale of 16.

### Reproduction

From the graphics worktree, run the standing lock check before each diagnostic. Both scripts only read local inputs. No apply or rollback is needed.

~~~powershell
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$image = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
foreach ($tool in 'shadow_projection.py','shadow_cells.py') {
    $gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
    if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { break }
    python -B "staged/graphics/$tool" $image $dump
    if ($LASTEXITCODE -ne 0) { break }
}
~~~

## Not verified

No live caster pose, light writer, projection output, hit order, converted list, cache state, shadow artifact, visual benefit or timing was observed. The saved vector describes one snapshot. No game launch, capture, configuration application or executable patch.

## Assumptions

Raw spans and map coordinates use unit scale. Orientation, height, position and plane are controlled inputs. The cell experiment uses file IDs as proxies for first-layer references and ideal endpoint distance without processor-specific reciprocal square-root error. Geometric intersections exclude the engine's full triangle acceptance tests and hit-record reuse. The projection uses doubles for extended intermediates. Preserve the original behavior until matched evidence supports a change.
