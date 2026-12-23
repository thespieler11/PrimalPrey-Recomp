# December attachment and scale checks

## Verified

**The saved local translation matches the predicted child in all 12 bytes.** Exactly one of 3,376 modeled frame records matched. A separate pair of temporary vectors matched a single record outside the proposed pair. These are byte comparisons with an archive reconstruction. Neither buffer records its owner.

After the [two default readers](EVE_DECEMBER.md#results), repeat from the lane root with the private archive and dump in place.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --selection
python -B -m Docs.stability.clip_normals "H:\Primal Prey Recomp\Lab"
python -B Docs/stability/clip_image.py --trace
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

### What the loader stores

0051C5F8 and 0051C602 test group flag 8 and a count of two faces. The code at 0051C60D–81B finds their two shared vertices and compares distances from the vertex unique to the first triangle in frame zero. It retains the nearer endpoint first. The frame loop starts at 0051C970. The negative of each loaded endpoint goes to frame +14's group entry at offsets 0 and +0C. The shared edge length goes to +24 at 0051CCD6. The group stride is 28 hex at 0051CE79. The other initialization path writes a literal 1 at +24.

The [reader](clip_attachment.py) repeated the all-frame merge, selected groups by those flags and counts and compared packed triples after converting file (X, Y, Z) to (Y, −Z, −X). It checked the archive member list and digests. Frame-zero endpoint ordering agreed at both modeled precisions for all 162 qualifying groups across 113 members. There were no ambiguous edges. The root's group 2 has identical endpoint bytes across all 171 frames. Both it and the child's group 0 give stored length 1.0 with either arithmetic model.

| Scratch | Comparison | Result |
| --- | --- | --- |
| 007AEAF0 | Near endpoint against the translation row of 007AEAC0 | Exactly one hit, the child selected independently by the [count analysis](EVE_DECEMBER.md#assumptions) |
| 007AE440 and 007AE400 | Near and far endpoints together, same group and frame | Exactly one hit outside the pair. Neither corresponding root endpoint matches |

At 00501B56–96 the single-frame path copies the near endpoint into instance +A8. The uncached path calls the translation builder through 0079E04C at 00501C15 with EDX pointing there. The saved [five products](EVE_STREAM.md) include this input. This comparison uses no fitted incoming matrix.

### Root packet initialization

Both intervening submission sites on the [recorded render path](SHADOW_QUEUE.md) initialize a pair of identity matrices and a packet scale of 1. The captured dispatch cell 0079E044 points to 005BBEA0. Its 007AE1A0 constant is the pair of floats (1, 0). The zeroes and shifted pair fill the remaining identity entries.

| Conditional call to 00501660 | Packet base before argument pushes | Matrix initializers | Packet +84 set to 1 |
| --- | --- | --- | --- |
| 00509D06 | ESP+24 | 00509B57 and 00509B61 | 00509B82 |
| 004FDDB2 | ESP+E8 | 004FD393 and 004FD3A0 | 004FD3C1 |

At the second site the temporary descriptor starts at ESP+7C. 004FDD15 and 004FDD23 copy the source record's +10 to ESP+C4, which is descriptor +48. The nearby literal 1 at ESP+C8 is **+4C**. At the first site the descriptor comes through EAX at 00509CF9. The [queue gate follow-up](EVE_QUEUE.md) excludes the second site's temporary descriptor from direct append and recursion if its fields stay intact. Prioritize the first site's descriptor and descendants.

**Packet reuse.** On the reviewed +58 zero arm, 00503F8B–B8 saves packet +4 and +44 in two 16-dword copies and +84 on the stack. 00504BD2–BF5 restores those fields after the child loop. A restored packet at the caller need not retain the child's incoming transform.

The static trace starts at the append call 0050306D and separately at the child return 00504BB2. From either point the only reachable normal exit is 00504C02. Removing either 00504BD2 or 00504BF5 from the control-flow graph cuts all paths to that exit. This assumes returning calls and says nothing about early exits before the append, exceptions, or the other submission arm.

The depth stride at 00501699 is 100 hex. The two save destinations at 0050169F–A5 are depth base +80 and +C4. The second save therefore spans +C4 through +103 inclusive. Its last dword shares the next depth's first matrix cell. This can affect the restored **second** matrix's bottom-right element (packet +80). It misses the saved position matrix and the stack scale. In 005BCAD0 the right matrix's fourth column feeds only the fourth output column. The point helper 005BB840 stores only the first three lanes. This address overlap alone does not explain the observed XYZ inputs. Actual alias use and effects outside these helpers are unverified.

### Which parent path fits the scratch?

These offsets distinguish the child submission descriptor from the **parent instance**. The parent instance is at ESP+14 and the child descriptor at ESP+10 in the parent frame after 00503FD4. The static check follows direct references up to the recursive call. It cannot detect all aliases or writes inside callees.

| Scale call | Selection in the reviewed arm | Expected effect if this parent was the last writer |
| --- | --- | --- |
| 005042CC | Child signed +62 nonnegative | Writes the far endpoint to 007AE400, then blends towards it using child +20. The far endpoint disagrees even before considering the blend. |
| 00504885 | Child +62 negative, finite +24 and +28 both nonzero, signed +60 nonnegative | Uses a parent face at +60 and builds its basis at 007AEAC0. No direct reference to either temporary vector. Both can retain older data. |
| 00504ADA | Remaining path with parent signed +10 nonnegative | Writes the near endpoint to 007AE440. The predicted near endpoint disagrees. |
| 00504B71 | Remaining path with parent signed +10 negative | Copies the parent matrix. Fails the conditional [norm test](EVE_STREAM.md#assumptions). |

The first and third predictions hold for current and interpolated frames because both root endpoints are constant. The first route's test needs +62 to select group 2. The third needs parent +10 to select that group. Treat 00504885 as the first path to check **only** with the assumptions below. Prior or later scratch reuse is a competing explanation.

### Can a valid parent face collapse during interpolation?

**No zero normal at the first normalization under the model below.** The [offline check](clip_normals.py) uses the hash-pinned parent and tests all pairs of stored frames, even transitions the game may never select. File axes differ by a signed permutation. No merge or extra face changes the 341 vertices or 594 faces here.

| EVE check | Result |
| --- | --- |
| 594 faces × 171 stored frames | 101,574 cross products. Smallest length approximately 0.0007047932873. |
| Each face × all distinct unordered frame pairs | 8,633,790 continuous intervals. All clear at zero in exact arithmetic. |
| Intervals unresolved at the conservative 2⁻¹⁶ component margin | 73. This count measures the limit of the first check. |
| Both directions of those 73 under the 24-bit rounding model | 146 checked, zero unresolved. |

0050439C–3D3 loads three indices from the parent's +7C array at stride 36. 00504438–559 optionally interpolates their coordinates with one instance +BC fraction. The two descriptor weights then place the attachment at `lerp(lerp(C,B,+24),A,+28)`. The cross product at 005045EF–67A uses **B−A and C−B** independently of those weights. Length and reciprocal follow at 00504698–69A. This separates a possible translation error from the first normalization.

For each frame let e and f be those two edges. Under a common blend fraction the normal is quadratic, with Bernstein controls e₀×f₀, (e₀×f₁ + e₁×f₀)/2 and e₁×f₁. If one component of all three controls is strictly beyond the same side of the margin, the whole segment clears it. Otherwise subdivide at the midpoint using integer arithmetic. Identical edge pairs share a certificate, with their multiplicities counted. The check requires every stored endpoint to clear the margin.

The margin uses u = 2⁻²⁴ for nearest rounding, assuming the [saved precision](EVE_CONTEXT.md) also applied here. The reader checks |coordinate| ≤ 3 and |edge component| ≤ 1.25. Rounding the difference, multiply and add in the blend costs less than 16u per coordinate (6u, just over 6u, just over 3u). Subtracting rounded coordinates therefore costs less than 40u per edge component including the final rounding. Each product then differs by less than 102u including product rounding. Subtraction leaves less than 208u total component error, below the 256u margin.

For the 73 exceptions, the second check keeps the original positions and tests each direction independently. Rounded scalar blends are monotone in the common fraction. Bound each coordinate by its values at the two interval ends, then bound differences and products with outward allowance for tiny x87 products. Subdivide until some component stays outside ±2⁻⁵⁰, or report unresolved after 24 splits. This leaves a nonzero squared length even at binary32 range. Synthetic tests include an interior collapse with two valid endpoints.

## Not verified

The check does not identify the actual parent, face, blend or vertex storage. It does not test the second basis normalization, the weights' magnitude, or the final projection dimensions. There is no new runtime capture.

The heap does not supply the live face ID, group selectors, weights, parent +B8, child dimensions or queue binding. A scratch match cannot date a submission. The face route has no positive execution marker here. No proof of stale dimensions, invalid geometry, focus loss or a fix follows. These checks concern the input to the upper clip. The [ordinal read](DECEMBER_CAUSE.md) is a separate defect. The offline replay still predicts 00528DDF on edge three after correcting only the first lookup.

## Assumptions

The blend exclusion requires an in-range face, unchanged archived coordinates and corner order, finite common fraction in [0,1], and nearest 24-bit arithmetic. It permits either frame order. Extrapolation and modified vertices need a separate check.

Use the [stream bounds](EVE_STREAM.md#assumptions) with the same two uncached submissions, correct scratch attribution, intact group records and no intervening writes. For the ratio test also assume the attachment's other linear factors preserve length, with accumulated rounding covered by the error allowance. At 00504698 and 00504714 the face route derives normalized directions, with a special case for a vertical normal. Poor conditioning still needs separate review.

Let P be the parent's X column length and C the incoming child's. Translation has no effect. A length-preserving basis and equal-axis ratio r give C = |r| P. Divide the upper bound on C by the lower bound on P. With a unit frame numerator the reciprocal gives the minimum magnitude of parent +B8. The table rounds outward.

| Rounded projection X scale | Maximum absolute ratio | Minimum absolute parent +B8 |
| ---: | ---: | ---: |
| −1599104896 | 0.083851 | 11.9260 |
| −1456349696 | 0.556555 | 1.7967 |
| 1599101824 | 0.078389 | 12.7570 |

A literal 1 from 00504871 fails all three under these conditions. The constructor initializes +B8 to 1 at 005175B2/005175D3, but 00517934 and 00518DFA can replace it. The initial value cannot stand in for the missing runtime value.

For the **same** valid selected parent group, 00501929–58 or 00501BA0–B6 computes the parent's local factor as (instance +B8 / frame length) × descriptor +48. The attachment then multiplies by frame length / instance +B8. These cancel in real arithmetic for finite nonzero terms. That leaves descriptor +48 and the parent's own incoming transform to check. Do not substitute the child's local scale 16 for the parent's +B8.

If the packet still holds identity at root submission and the remaining root rotations also preserve length, the magnitude of root descriptor +48 should fall in one of the [incoming norm intervals](EVE_STREAM.md#assumptions). In table order they are 1.31869–1.41174, 9.27734–9.37039 and 1.22673–1.31978. The first and third overlap slightly. A value near 1.273 selects only the third. A value of 1 challenges all three. These are conditional predictions, including the existing rounding allowance. A reused packet needs verification at consumption.

On matching private evidence first check the child descriptor selectors, then the parent instance +10 and +B8, its descriptor +48, and the packet matrix and +84 scale. A different group, stale scratch, cache hit or non-isometric basis invalidates the corresponding inference. Check emitted point values and the independent dimension words before attributing the extreme raster coordinates.
