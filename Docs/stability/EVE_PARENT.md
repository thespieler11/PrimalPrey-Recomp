# December 608 · testing the attachment against the saved box

## Verified

**No stored parent pose passed the conditional attachment test.** This check varies the child orientation and scale beyond the [two fitted examples](EVE_STREAM.md#discrete-scale-and-parent-box). Some orientations fit the box. The remaining problem is where the attachment would have to be. The closest Z miss measured **4.0101 source units**, with 0.25 allowed.

Run the [default readers](EVE_DECEMBER.md#results) first. From the lane root the following reads only the preserved incident and archive.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --parent-fit
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

The [reader](clip_envelope.py) starts from the positive X case, with the [reconstructed last point](EVE_LAST_VERTEX.md) and the three conditional corner positions. The synthetic draws 30583 and 30576 do not enter the calculation.

| Filter | Remaining |
| --- | ---: |
| Stored parent frames × candidate face selections | 101,574 |
| X width within 0.19 | 213 |
| Attachment origin also within the face's X range, allowing 0.19 | 62 |
| For those 62 cases, test each of 62 surviving rotation sectors | 3,844 case-sector pairs |
| Y width within 0.23 | 325 |
| Z width within 0.23 | 93 |
| Last-point Z consistent with attachment on that face, allowing 0.25 | 0 |

The two counts of 62 have different units. Every sector represents an interval of angles. The filters admit extra combinations by testing each axis separately. A single valid attachment has to pass all of them.

### Four X values constrain the missing transform

Let (a,b,c) be the composite X column and T its translation. The [point writer](EVE_STREAM.md#replay-with-the-actual-operation-order) combines rounded ax + by with rounded cz + T. The recovered outputs are between 4134 and 4136. The four input lengths are below 0.281. With column length at most 21 the linear contributions are under 6, so T, the rounded cz + T and the output all have binary32 spacing h = 1/2048.

For each anchor, the rounded cz + T differs from T by an integer k times h. Then cz must be within h/2 + 2⁻¹⁹ of kh. Also ax + by must be within the same margin of output − T − kh. The extra allowance exceeds three roundings of terms below 8. Closed intervals retain halfway cases.

* The reader first solves the affine row at all 16 corners of the four-output error box with twice that margin. It obtains bounds for a, b, c and T.
* It intersects the possible c intervals for all four integers k. For each surviving T on the grid it clips the (a,b) polygon by the four pairs of inequalities. The intersections use rational arithmetic. There are 26 nonempty regions and **15 translations**, 8461536h through 8461550h.
* Every region vertex is within 0.028 of the zero-error X gradient. Convexity extends the distance bound to the full region. Projecting onto the central direction bounds the minimum length from below. Maximum vertex length bounds it from above. If the gradient length is within 1/128 of 16 times the initial [script scale](EVE_REGISTRATION.md#what-selects-the-scale-and-group), **288 draws** remain, 30436 through 30723 inclusive. This extra draw count is independent of the subsequent orientation test.

### From X to the other axes

The saved local linear map has stretch below 16.01 and inverse stretch below 0.063. Inverting the central gradient gives an incoming X column of length between 1.27 and 1.28. For incoming length below 1.31 the three-term SSE composition contributes less than 0.00001 to column error before inversion. Thus 0.063 × (0.028 + 0.00001) fits within **0.0018**. The local translation length is below 0.00001. The incoming X translation and composite T agree to within 0.001 under the stated model.

For an exact positive uniform rotation and scale, the other columns rotate about X. Moving the actual X direction to the central direction by the shortest rotation moves either transverse column by at most the same distance, including a common length change. The reader tests 16,384 equal sectors about the central direction. A half-sector moves a column by less than 1.28π/16384. Allowing 0.00005 departure per column from an exact scaled rotation gives 0.0018 + 2 × 0.00005 + 1.28π/16384 < **0.0022**.

For each corner difference d in local transformed coordinates, compare d dotted with the difference of the candidate Y and Z columns against the difference of normalized Y inputs divided by the saved Y multiplier. Translation cancels. The tolerance is 2 × 0.0022 × |d| + 0.005. The last term covers four position errors of 1/1024 and two [projection errors](EVE_SELECTION.md) of 5 × 2⁻²⁰ divided by a multiplier above 0.0125. Out of 108 Y scales only 1280791424 and 1287902080 survive, across 62 sectors.

The reader uses last Z to recover the incoming Z translation and a corner's projected Y to recover Y translation. Every marked child position is more than 0.1 inside the box at the sector centers. This exceeds the combined position and origin uncertainty with local lengths at most 4.5. Under two visits all six extrema must therefore come from the parent.

### Why the attachment check matters

In the [parent reconstruction](clip_parent.py), changing one incoming column by d changes a width or face offset relative to a box edge by at most 5.82865 × 16 × 1.00001 × |d|. The factors are a diameter bound, inverse attachment scale and checked inverse basis stretch. Adding two endpoint errors of 1/128 gives less than 0.19 in X and 0.23 in Y or Z. For the Z origin add 3.7 × 0.0022 and 1/1024 for the last point. The result fits inside 0.25.

With both weights in [0,1], the [nested interpolation](EVE_ATTACHMENT.md#can-a-valid-parent-face-collapse-during-interpolation) stays between the three face vertices on each axis. This requirement is what rejects the last 93 combinations. As a sensitivity check, a separate exploratory rerun with wider column and placement allowances (X width and placement 0.32, Y and Z widths 0.36, Z placement 0.40, transverse column 0.0036) left 21 combinations. The 4.0101 gap applies only to the cases passing the original earlier filters.

## Not verified

No live frame pair, interpolation fraction, weight range, child dimensions or actual draw was recovered. This stored-frame result does not apply to [blended poses](EVE_BLEND.md). A surviving sector would still need a common transform and the same two weights on all axes. The missing point and queue pages prevent identifying the first wrong value. The [second bad read](CLIP_REPLAY.md) remains a replay prediction. No game run, capture or repair.

## Assumptions

This uses the positive X case from the [scale analysis](EVE_REGISTRATION.md#assumptions), stable two-visit selection, same marked vertices and box, matching scratch and final-point attribution, face attachment, valid archived indices and no cached or deformed stream. Require an unblended parent, factor 16, convex weights, the saved nearest 24-bit arithmetic, positive near-uniform rotation, the column bounds above, parent reconstruction within 1/128 per endpoint and child evaluation within 1/1024 per coordinate. The weight gate itself checks for nonzero values. It does not establish convexity. Changing these inputs calls for a separate test.
