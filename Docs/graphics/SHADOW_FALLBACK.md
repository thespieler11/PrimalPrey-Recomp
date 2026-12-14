# Shadow contacts at the fallback endpoint

## Verified

**Preserve the first accepted face in cell order.** In the offline model, substituting the highest face changes the contact height in 358 probes per hunt and 870 in the gallery at the traced constructor scale. The final shadow row factor stayed the same in every eight-corner comparison below. These observations support a fidelity check for native reconstruction. They provide no reason to change the staged quality profiles.

The [local diagnostic chart](samples/shadow-fallback.png) compares two scales and an overlapping water and terrain example. It uses calculated values and texture names. The PNG stays in the ignored samples directory. The [generator](../../staged/graphics/plot_shadow_fallback.py) uses the existing local Pillow installation and Windows Segoe UI fonts.

### Which surface does the fallback select?

The [earlier projection study](SHADOW_PROJECTION.md) left hunt target 7342 at starting cell 3844. Its raw endpoint cell 1476 contains 18 faces. One passes the model's XZ and height checks. The [parser constructor](HUNT_SETUP.md) supplies a scale of 16. The mode 2 vertex loop at 004F5007–004F5057 multiplies all three coordinates by parser +A4. The grid step scales too. A 600-unit horizontal displacement in parser space then covers 37.5 map units.

| Scale | Endpoint cell | Faces listed | Accepted file face | Y in parser units | Y in map units |
|---|---:|---:|---:|---:|---:|
| Raw 1× | 1476 | 18 | 15836 | 99.92745 | 99.92745 |
| Constructor 16× | 3716 | 18 | 33672 | 3244.15063 | 202.75941 |

Both hunts give the same result. At 16× the independent barycentric height at that XZ differs by less than 0.00015 parser units. This compares the two calculations for the same face. It does not establish which scale was active during gameplay.

### Trace in the pinned image

The [endpoint reader](../../staged/graphics/shadow_fallback.py) checks the private image and saved dispatch before reading the [map data](HUNT_MESH.md). Addresses below are preferred x86 VAs.

| Site | Operation |
|---|---|
| 00512ED7–00512F37 | Each caster corner calls 00516B50 with zero and −1 on the descriptor's +20C collection. The zero-size path clears pointer +210, count +214 and capacity +218. Each corner starts a new selection. |
| 0051118B–0051125D | After the initial scan fails, scale the direction by the square root of the distance limit divided by horizontal direction length. Add the original corner. The saved vector points toward negative Z with X zero. The model uses ideal horizontal reach 600. |
| 00511528–005115CA | Walk the [mode 2 first-layer list](HUNT_GROUPS.md) at +20/+24. Test XZ using 004DEBE0. Pass the resulting XYZ to 00510540 and stop after success. The reader keeps later hits for comparison. |
| 004F520E and 004F44E0 | Construct the face plane from the three scaled vertices using a normalized cross product and negative dot with the first vertex. |
| 004DEBE0–004DED61 | Reject XZ outside the triangle bounds and a zero Y normal. Solve plane Y, allowing 0.001 beyond the vertex height range. |
| 004DED62–004DF005 | The saved vertex comparison at 005BB740 checks XYZ equality. Axis-aligned edges use the open interval between endpoints. Other edges allow an absolute difference below 0.001 between the X and Z interpolation fractions. The remaining cases use crossing parity. |

### Conditional sample

The subsequent [direct scan comparison](SHADOW_DIRECT.md) isolates the starting cell's tighter diagonal test. Its gallery results also show sensitivity to rounding at flat surfaces. Keep the geometric control below separate from that reconstruction.

Start from the same synthetic T. rex frame-zero height and centroid offsets used in the projection study. Keep cases with the intended file face absent from the starting list and no other eligible geometric line intersection there. Recompute eligibility at each scale. The 360000 squared-distance limit stays in parser units. Hunt targets 7518 and 20093 lose all starting alternatives at 16×, increasing the sample by two.

| Map | Scale | Probes | Outside grid | Empty list | Listed but no hit | One hit | Multiple hits |
|---|---:|---:|---:|---:|---:|---:|---:|
| Each hunt | 1× | 1,878 | 935 | 108 | 14 | 242 | 579 |
| Each hunt | 16× | 1,880 | 0 | 92 | 21 | 1,277 | 490 |
| Gallery | 1× | 3,138 | 3,138 | 0 | 0 | 0 | 0 |
| Gallery | 16× | 3,138 | 822 | 373 | 24 | 743 | 1,176 |

At 16× a later face was closer in Y to the start in 356 cases per hunt and 786 in the gallery. For hunt target 18628 at cell 1650, the first accepted face is 1986 at Y 1156.91. Its first texture is water. Face 17186 starts with dirt and is higher at Y 1179.10. Texture names alone do not establish visibility.

**Independent check.** At 16× the model accepts six additional face instances per hunt and three in the gallery compared with inclusive barycentric containment. All barycentric hits were also accepted. The first ID agrees for every hunt probe. For gallery target 2295 the model selects face 37 before face 54. The X and Z fractions on a sloped edge of 37 differ by about 0.000882, inside the modeled tolerance. The two selected heights differ by about 0.0464 parser units. Among common first hits the largest absolute Y difference is below 0.00084 per hunt and 0.00021 in the gallery. Across all common hits the largest is about 0.09012 on the nearly vertical hunt face 43800.

### Does the choice change row weights?

The [contact comparison](../../staged/graphics/shadow_contacts.py) puts the box's low-X, high-Y, low-Z corner at each multi-hit start, using the measured T. rex frame-zero spans scaled by 16. It swaps horizontal spans for a second orientation. For every other corner keep the first geometric line hit if present. Otherwise use the corresponding conditional endpoint. Compare first versus highest fallback at every corner together, leaving direct intersections unchanged.

The grid bounds at 00511A9E–00511B39 read X and Z. The row factor at 0051309D–0051315F uses the entire receiver box. A change in Y may disappear when another corner supplies the maximum or the transform clamps to one.

| Map | Boxes per orientation | Factor changed using only the target corner | Factor changed with all eight corners |
|---|---:|---:|---:|
| Each hunt | 490 | 1 | 0 |
| Gallery | 1,176 | 0 | 0 |

Counts matched at 0° and 90°. In the isolated hunt case 8950 the unturned factor changes from about 0.435 to 1. The full box masks the difference. The comparison covers 4,312 box evaluations including the repeated hunt geometry. The tests also include a synthetic box where changing height does affect the factor.

### Reproduction

From the graphics lane root, the two readers print numeric summaries. The optional plot step creates a new local file only if the sample is absent. Nothing is applied and no rollback is needed.

~~~powershell
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$image = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
$checks = @('shadow_fallback.py', 'shadow_contacts.py')
if (-not (Test-Path -LiteralPath 'Docs/graphics/samples/shadow-fallback.png')) {
    $checks += 'plot_shadow_fallback.py'
}
foreach ($check in $checks) {
    $gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
    if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { break }
    python -B "staged/graphics/$check" $image $dump
    if ($LASTEXITCODE -ne 0) { break }
}
~~~

## Not verified

Live scale, actual fallback frequency, contact selection in a running hunt, rendered appearance and frame cost remain open. The local plot is a diagnostic. No game or Unity launch, capture, patch or config application occurred.

## Assumptions

The study uses file order as a proxy for first-layer order, scaled model and terrain coordinates, the saved direction, synthetic boxes and a geometric control for the initial line scan. It approximates x87 intermediates with doubles and the processor-specific reciprocal square root refinement with a rounded host square root. The direct scan's exact triangle predicates and any resulting change to fallback eligibility still need a separate comparison.
