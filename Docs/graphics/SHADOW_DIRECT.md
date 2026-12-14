# First contact in the shadow grid

## Verified

**Keep the two edge tolerances separate.** The [direct scan](../../staged/graphics/shadow_direct.py) models the saved zero-X light direction and the traced 16× scale. Substituting the [endpoint](SHADOW_FALLBACK.md) tolerance in the starting cell changed which triangles reached the shadow receiver list in a synthetic hunt example. Both original settings and Q2 stay unchanged.

### Traced decisions

| Preferred x86 VA | Modeled behavior |
|---|---|
| 00510F12–00510F63 | Walk the mode 2 first-layer list in order. Reject absolute normal/direction dot products at or below 1e−9. Solve for a signed line parameter and round it to a float. |
| 00510F67–00510FB5 | Scale and add the direction, subtract the original start and require squared distance strictly below 360000. The pinned SSE dot product adds X and Y before Z. |
| 005101F0–00510325 | Reject a zero Y normal and points outside any of the triangle's three coordinate ranges. The Y comparison has no padding. |
| 00510326–0051053F | Test vertex equality, open edges and crossing parity. On diagonal edges compare the rounded X fraction with the Z fraction. The open difference interval is (−1e−9, 1e−9). The fallback at 004DEF02 and 004DEF0F uses (−0.001, 0.001). |
| 00510FEB–00511035 | Record the first accepted result. The saved direction skips grid continuation for this caller. If no face succeeds, the separate endpoint route remains available. |

### Isolating the edge test

Use the [same centroid starts](SHADOW_PROJECTION.md) and first T. rex frame height at 16×. Evaluate every eligible target, including those present in their starting list. Widen only the diagonal edge comparison. Keep the dot threshold, XYZ checks, cell order, arithmetic and conditional endpoint fixed.

| Map | Starts | Original direct hits | Earlier face selected | Replaced endpoint | Added contact |
|---|---:|---:|---:|---:|---:|
| Each hunt | 36,399 | 34,519 | 20 | 0 | 0 |
| Gallery | 6,220 | 2,806 | 3 | 1 | 1 |

For each changed start, anchor the low-X, high-Y, low-Z caster corner there. Compare the same eight corners at two horizontal orientations. Use the [receiver replay](HUNT_RECEIVERS.md) with fresh markers and the saved zero padding and bypass values. Among 40 boxes per hunt, two had different grid bounds, one had a different accepted face set and one changed the row count. In the 10 gallery boxes one changed grid bounds and none changed accepted faces or row count. Both hunts repeat the same geometry. These are selected stress cases.

- **Hunt 24863.** The wider test accepts water face 6954 first. Its two fractions differ by about 0.00007675. With the longer span along Z the inclusive grid changes from (46, 38)–(47, 40) to (46, 38)–(47, 41). Accepted face count rises from 16 to 24, adding IDs 25348 through 25355. Both factors clamp to 1.
- **Hunt 28631.** Water face 7028 precedes 28631 under the wider test. The same orientation retains 18 faces. Factor changes from 0.379860 to 0.370975, taking the 64-side table length from 24 to 23.
- **Gallery 1447.** Direct face 7379 displaces endpoint face 2724. For target 2795 the wider test adds face 77 where both original routes returned no contact.

### Independent geometry check

The previous double-precision barycentric line control and the reconstructed direct test agreed on every hunt start's first ID or miss. In the gallery, 276 starts had a geometric intersection but no modeled direct hit and 46 returned a different first ID. Of those 322 differences, 309 involved a flat reference surface with a rounded Y outside its zero-width height range. For gallery target 2 the candidate Y is 148.02337646 and face 237 is at 148.02336121. The direct XYZ check fails before any edge tolerance is used. Keep this distinction when interpreting the earlier gallery fallback sample.

### Reproduction

Run from the graphics root. The diagnostic only reads local files. No apply or rollback is required.

~~~powershell
$gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
if ($LASTEXITCODE -eq 0 -and $gate -eq 'NOT_GAMING') {
    $env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
    $image = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
    $dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
    python -B staged/graphics/shadow_direct.py $image $dump
}
~~~

## Not verified

Runtime activation, actual corner placement, visible shadow edges, cache history, timings and any improvement remain unverified. No launch, game capture or deployment.

## Assumptions

The model uses file order for first-layer IDs, a fresh descriptor, the incident vector and constructor scale. Double intermediates approximate x87, the plane normal uses a rounded host square root, and the fallback uses ideal 600-unit horizontal travel. The geometric control tests the unrounded synthetic line. It does not isolate every source of precision loss. Retain the reviewed behavior until matched runtime evidence is available.
