# Widescreen triangle coverage on the hunt mesh

## Verified

**Map conversion update.** These counts describe file geometry. The [mode 2 replay](HUNT_CONVERSION.md) finds group 17726 already selected for face 43764 and its code excluded by the pass. The three remaining modeled group gaps after combining sweeps were all at 32:9.

**Capacity update.** The [allocation trace](HUNT_CAPACITY.md) identifies a separate restore path with 187 modeled slots at the same span. The 559-slot result below applies only to setup. The conservative extension exceeds the smaller budget in 258 of the 1,152 modeled 32:9 views.

**A horizontal angle change alone is insufficient in some modeled views.** The [triangle check](../../staged/graphics/hunt_faces.py) found 439 of 3,456 synthetic views with at least one triangle intersecting the wider camera volume and absent from the original grid list. Combining original and widened sweeps reduced that count to 11. Ten of those views had a missed triangle entirely outside the original 4:3 camera volume. The remaining case also touched the reference view.

No gameplay was observed. A triangle can intersect the view and still be hidden or face away from the camera.

| Target | Original list misses a face | Combined lists miss a face | Combined lists miss a face wholly outside 4:3 | Peak extra columns for full volume | Peak total cells |
|---|---:|---:|---:|---:|---:|
| 16:9 | 4 | 2 | 1 | 10 | 151 |
| 3440×1440 | 16 | 0 | 0 | 14 | 172 |
| 32:9 | 419 | 9 | 9 | 17 | 203 |

Each row covers 1,152 views. The last two columns are independent maxima for appending every column intersecting the wider volume to the combined list, preserving all earlier entries. All lists fit the primary 559-slot model at span 22. The sweep angle and resulting list depend on aspect, so the residual counts need not increase monotonically. All post-combination omissions occurred at +75°, −75° or −60° pitch. No post-combination triangle gap was found at absolute pitch ≤45° in this sample.

### Reproduction with a complete scan

The 16:9 case at grid eye (40.25, 7.3287268682, 8.75), heading 180°, pitch +75°, roll 0° omits zero-based face **43764**. A separate loop bypasses the column prefilter and clips all 36,979 linked triangles. It finds the same single omission. The clipped triangle has normalized XY area 0.0005913, with the full screen spanning [−1,+1] on both axes. Its clipped projection lies near the right edge. There is no 4:3 intersection. The 110-cell combined list contains none of its seven cell references. Appending nine projected columns gives 119 cells and removes that geometric omission in the complete scan.

Use the graphics worktree and perform the prescribed gaming check before running each command. Only the Python standard library is needed. No file export, executable launch or installation.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_faces.py $exe $dump
python -B staged/graphics/hunt_faces.py $exe $dump --witness
python -B staged/graphics/test_hunt_faces.py -v
```

### How the check works

1. The [mesh study](HUNT_MESH.md) established equal vertex records, face indices and cell lists in the two hunts. Read cretaceous13 once, verify the spatial index and use only faces linked to the grid. Skip the gallery.
2. Sample a 4×4 pattern across the hunt. X is 8.25, 24.25, 40.25 or 56.25. Z is 8.75, 24.75, 40.75 or 56.75. Interpolate the highest nonvertical triangle crossing each location, then add 0.125 grid units for a synthetic eye. This can select scenery. No claim of walkability is intended.
3. Test headings from 0° to 315° in steps of 45°, fixed roll zero, and pitches 0°, ±30°, ±45°, ±60° and ±75°. Use the [recorded angle lookup and tilted camera](HUNT_PITCH.md), near 1, far 1267, grid spacing 256 and original FOV 55°. The wider projection retains the reference vertical framing.
4. For speed, examine only unselected columns intersecting the projected camera volume. Exclude any face referenced from a selected neighbor. Clip the remaining triangles to the map and then to the near, far, left, right, top and bottom planes. Test the surviving faces against the reference planes separately. Boundary contact counts in the sweep. The full scan also requires positive projected area for the specific omitted face.

## Not verified

The camera height rule is synthetic. Maximum reachable pitch, actual camera scale, material layers, clipping precision, visibility after occlusion, CPU subset eligibility, sprite coverage, draw order and frame cost remain open. The full scan shares clipping math with the sweep and independently checks its spatial prefilter. It validates one pose. There is no demonstrated rendering defect or approved change.

## Assumptions

Use the projected columns as an offline coverage check. Before considering a runtime extension, ENGINE should verify active camera bounds, the separate conditional lists and the cost of additional cells. Preserve reference ordering and eligibility. Reject a proposed wider route if an added column would exceed a work buffer or change the existing view. Never reduce draw distance to make it fit. Keep the original view available. No config changes or rollback actions are required.
