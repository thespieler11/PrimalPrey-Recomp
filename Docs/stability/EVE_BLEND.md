# December 608 · a common parent and child transform

## Verified

The later [table-based replay](EVE_POSE.md) matches all six endpoints with different fitted parameters. The controls below describe the earlier continuous fit.

**One synthetic blend reproduces the fitted child matrix and predicts the older polygon.** Of 592 modeled parent faces, only the final one, ordinal 591, gave the ordered pairs (26, 74), (25, 74), (34, 75) at ordinary 64 × 64 dimensions. These match the [saved polygon](DECEMBER_CAUSE.md) after reversing the buffer's cyclic storage order. The fit used the box and the child constraints. It did not tune the weights to those six older integers.

Run the [default readers](EVE_DECEMBER.md#results) first, then the following offline checks from the lane root.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --blend 0.71435546875
python -B Docs/stability/clip_image.py --trace
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

The first command checks all 171 candidate transitions at a **single** fraction. Only the fraction above also runs the fixed parent reconstruction. Use 0.25, 0.5 and 0.75 for the other samples. Use `--parent-fit` separately for [stored frames](EVE_PARENT.md). No game, heap modification or asset export is involved.

### Which frames can be mixed?

* 0051B798 compares the extension to .FMF. The other branch reaches slot +8 at 0051B889. The model constructor installs 005C52BC and that slot points to 005195A0. At 0051ABF5 the track length goes to +0C. The loader copies signed frame words to the array at +14, then four-byte values to the array at +18. The two cursor advances are 0051AC66 and 0051ACA4.
* On the animated submission path, 00501724–58 indexes model +30 and uses the active key's signed word to select a frame through model +1C. Its pointer becomes instance +68. The next key goes to +6C through 00501793–A8. At the end of the track, bit 0 at playback state +8 permits wrapping to key zero. Without it the end clears the second frame and fraction.
* 005017B8–C8 divides playback state +18 by the current key's duration and stores the fraction at instance +BC. The eight candidate tracks have positive finite durations. Their lists give 164 adjacent transitions and seven additional possible wraps. The one-key track adds no distinct pose.
* 005017F5–800 also clears +6C and +BC when packet +A0 is zero. On the reviewed root path 00509B67–73 copies parser +4230 into that slot. Mode 2 setup at 004DC381–84 takes it from input +1C, initialized to 1 on the constructor path at 004803E5. The actual parser field at 0F684278 is absent. This is separate from the display setup packet.

### Comparing samples

The [reader](clip_parent.py) uses a shared binary32 fraction with rounding after subtraction, multiplication and addition. At each sample it checks 171 × 594 = 101,574 transition and face combinations, with the same 337 parent marks. It repeats the [positive orientation checks](EVE_PARENT.md). Then it requires a single convex point on the face to satisfy the X, Y and Z placement intervals simultaneously.

| Fraction | X width / X placement | Y width / Z width / Z placement, in sectors | Only candidate after Z placement | Common-weight sector and Y-scale combinations |
| ---: | ---: | ---: | --- | ---: |
| 0.25 | 216 / 52 | 690 / 145 / 18 | 29 → 20 loop, file face 191 | 0 |
| 0.5 | 233 / 66 | 667 / 111 / 40 | 29 → 20 loop, file face 191 | 0 |
| 0.75 | 209 / 65 | 600 / 170 / 62 | 26 → 27, file face 20 | 110 |
| 1463/2048 | 201 / 65 | 599 / 178 / 62 | 26 → 27, file face 20 | 110 |

The counts after X placement include rotation sectors, and the last column also counts compatible Y scales. Each nonzero result there represents **one** frame pair and face. The [joint test](clip_envelope.py) clips a triangle of barycentric weights against all three coordinate intervals. The Y origin comes from last Z plus the first corner's Y−Z constraint, corrected for its local offset. Its 0.27 allowance includes 0.23 for the parent, less than 0.01 for last Z, less than 0.02 for the two transverse columns at local length ≤ 4.5 and less than 0.003 for point and projection errors. Closed edges make this a necessary test. Actual face selection also needs nonzero weights.

### Forward check at 1463/2048

1. The positive fit for draw 30583 identified an interval near 183/256 on 26 → 27. A finer search used steps of 1/4096 and intersected the attachment weight constraints from both extrema on every axis. At 2926/4096, an interior solution gave descriptor weights approximately 0.17116289 and 0.12362605. These values were fitted, not read from the dump.
2. Compute the origin on file face 20 by interpolating from C toward B, then toward A. Build the [rounded face basis](EVE_ATTACHMENT.md). Solve the linear parent from the positive incoming example by scaling the inverse basis by 16. Round each coefficient once and choose the parent translation after evaluating the transformed origin.
3. Forward SSE composition reproduces every component of the fitted incoming matrix. The six signed errors of the recomputed parent box, in min XYZ then max XYZ order, are −0.00439453125, −0.0001220703125, −0.005859375, +0.00390625, +0.00390625 and +0.00537109375. All are below 1/128 in magnitude. They are **not** byte matches.
4. Use the **recorded** projection terms. The ordinary parent gives the older polygon at 591. The child fit rejects 592–607 in X and reproduces all six corner components of 608 using the previously fitted rounded scales 1599101824 and 1280791424. With ordinary 64 × 64 dimensions those same child marks give 53–84. The two zero counters and polygon closure are rechecked in the dump.

### Recompute the projection instead of borrowing it

The synthetic example **fails this stricter check**. With the same child positions, [box_translations](clip_axis.py) gives five possible translations for each set of X endpoints. This is an outer bound assuming an origin of the same sign and within a factor of two of each endpoint. Each value must reproduce all three signed X words at 608 and the last projected X word with one shared multiplier and translation.

| X endpoints | Reciprocal width | Captured translation in bound | Four-word matches |
| --- | ---: | --- | ---: |
| Saved | 0.0101885730401 | Yes | 1/5 |
| Reconstructed at 1463/2048 | 0.0101877115667 | No | 0/5 |

The fitted width exceeds the recorded width by 0.00830078125. Even a close match in world units is insufficient at this scale.

The same command sweeps 513 fractions j/4096 for j from 2670 through 3182 on 26 → 27. Each step holds face 20, the two fitted weights and target incoming matrix fixed. It recomputes the face basis, solves the parent matrix again, composes the child and evaluates all four child positions. Of the 513 samples, 23 put every endpoint within 1/128 and seven exactly regenerated the target incoming matrix. Only 2927/4096 and 2929/4096 admitted a translation producing all four X words with the rebuilt multiplier. **Neither matched the saved multiplier, translation or box.** The maximum endpoint error for both was 0.00634765625. The integer words alone cannot identify the pose. These counts cover this grid only.

### Independent check against the captured angle table

The 16,385 binary32 values at 0079E110 are monotone and agree with sin(iπ/32768) to within 5 × 10⁻⁸. The paired lookup at 005BA890 selects a quadrant with 0xC000 and an index with 0x3FFF. It reads from that table in forward and reverse order. The full three-axis path at 005BCE48 calls the Z, Y and X builders and multiplies twice. See the [image checks](clip_registration.py).

For one product with each axis used once, there is an off-diagonal entry equal in magnitude to the middle rotation's sine. The first and last rotations leave the corresponding row and column untouched. This remains a necessary condition for any axis order, transpose or sign choice. With uniform scale 16 × initial_scale(30583), the [reader](clip_parent.py) checks the six magnitudes against the captured table multiplied by that scale and rounded once. **Zero of the 513 reconstructed parent matrices pass this narrow check.** The smallest absolute gap at 2926/4096 is 0.000084400177. At 2927 and 2929 it is 0.000027418137 and 0.000087738037 respectively.

There is a reason to examine a second rotation. The loader uses FPATAN at 0051CCE8, 0051CD74 and 0051CDAE before storing group fields +1C, +18 and +20. The blended submission branch interpolates those fields into +9C, +A0 and +A4. The first rotation call at 00501A18 is followed by the +54 method. The second at 00501A5E takes descriptor +38, +3C and +40 with two sign changes. A combined product need not retain a pure sine. Reconstruct the group correction before using this control to filter object angles.

## Not verified

The actual frame, activation of interpolation, face, weights, draw, object angles, dimensions and queue contents remain unknown. The sine check excludes only the exact single-rotation construction above. The earlier polygon could be stale. One matching face within this example does not establish uniqueness across all blends. No fix or gameplay reproduction.

## Assumptions

Use the [parent assumptions](EVE_PARENT.md#assumptions) with a shared two-frame blend replacing the stored pose. The group selection must emit 592 parent faces and the 36 child faces in the modeled order. The last nonempty polygon must belong to this draw for the 591 interpretation. The test supports further investigation of different projection dimensions between visits. It cannot establish where those dimensions came from. The illegal ordinal read at 00528DCA and predicted second read at 00528DDF remain separate.
