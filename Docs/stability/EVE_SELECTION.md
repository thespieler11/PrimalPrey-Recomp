# December 13 · can one child transform explain the three corners?

## Verified

**One numerical example reproduces all six stored components of face 608.** It uses a single uniformly scaled transform, all 27 positions marked by the candidate group, and different X and Y dimension words. It also reproduces rejection of the preceding 16 child faces in X. With the same positions and both dimensions set to 64, all 54 components lie between **53 and 84**. The upper X limit is 127. This establishes feasibility within the stated model. The live dimension words are missing.

### Reproduce on EVE

Run both [original readers](EVE_DECEMBER.md#results) first. Require the same archive census, candidate starting at 592, group 1 face 16, predicted IDs 357–359, and [last-vertex checks](EVE_LAST_VERTEX.md). Then run the following in the lane root.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --selection
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

The [additional check](clip_selection.py) reads the two hash-pinned candidate archive members into memory. It checks the child header, visibility byte, grouped faces and merged count again. The [SSE follow-up](EVE_STREAM.md) uses the root's 171 frames for a separate bound. No asset or transformed vertex list is exported.

### Which vertices have to fit?

The prepass at 00512C19–48 and emission at 0051270D–3C both test flag 0002 set, 0800 clear, a nonzero frame byte, positive face count and a nonnegative group field at +0C. Emission clears and rebuilds bit 4000. Prepass also requires a positive tuple count to mark positions. The [tuple and face lists](MODEL_REMAP.md#a-second-representation-of-the-corner-ids-survives-model-preparation) have a common construction path. The prepass marks IDs at 00512C54–75. Only marked IDs update the box at 00512C9A–00512D7C. Both passes use parser +47364, record +98 and a 24-byte stride.

The one-frame candidate merges 33 positions to 31. The selected 36-face group references 27 merged IDs. Three of its later faces reference the last point. Thus the four measured or inferred X positions can be tested against the same marked set. This conclusion requires stable group selection and agreement between the two index representations.

### One affine map

Use the three candidate corners and last point as four independent anchors. For each of the [26 X scale choices](EVE_LAST_VERTEX.md), their reconstructed world X values determine an affine function of archived position. The loader's axis permutation and reflection preserve affine weights. Compute a marked point's weights w with exact rational arithmetic, including the weight at the last point so the four sum to one. If every world coordinate can deviate from the affine result by at most e source units, the predicted X has radius e × (1 + sum of absolute weights). The extra one allows error in that point itself.

At e = 1/128, **23 of 26** scales force a marked position outside the recorded X box. Even the closest exclusion needs at least 0.097323022 source units up to rounding. The other three fit the X box at zero error. Propagating the intervals through projection and checking for signed wrap gives the following predictions. Each earlier face has all three X values below zero or all above 127. A range crossing a wrap is treated as inconclusive.

| Rounded X scale | Predicted last X, hex | Earlier child faces forced out in X |
| ---: | --- | ---: |
| −1599104896 | 81A58780 | 16/16 |
| −1456349696 | 8CED2980 | 16/16 |
| 1599101824 | 7E5A6880 | 16/16 |

### Additional test for a uniformly scaled rotation or reflection

Let Q = (Y − Z)/√2. World X and Q are orthogonal unit directions. In the candidate triangle plane, the largest projected stretch into (X,Q) must equal the common scale. Orthogonal projection cannot increase length, and the plane contains a direction parallel to the projection plane. Compute that stretch as the largest singular value of the two projected rows restricted to the triangle. Compare it with the length of the full X gradient from the four anchors.

Each of the 108 positive rounded Y scales has a unique normalized input triple on the recovered grid. None uses the clamp. Differences cancel translation. Divide those differences by √2 times the recovered Y coefficient to obtain Q differences. The two rounded products and their sum introduce at most 5 × 2⁻²⁰ normalized error per corner in this box. The final near-cancelling addition is exact. Thus the Q error bound is √2 × e plus that rounding allowance divided by √2 times the coefficient.

The checker evaluates the largest gradient perturbations at the corners of the unit error boxes. Convexity bounds all interior errors. It adds the X gradient error and the two-row Frobenius error to bound the discrepancy in stretch. The affine test uses exact fractions. This secondary test uses binary64 with an extra 1e−8 comparison margin.

| Error e per world component | Allowed stretch discrepancy | Pairs passing necessary checks |
| ---: | ---: | ---: |
| 1/4096 | 0.08429544 | 2 |
| 1/2048 | 0.14591334 | 3 |
| 1/512 | 0.51890698 | 3 |
| 1/256 | 1.01705801 | 8 |
| 1/128 | 2.01358122 | 16 |

The tightest row allows one final binary32 rounding at these magnitudes. Intermediate operations may introduce more error. Its two scale pairs are (1599101824, 1280791424) and (1599101824, 1287902080). The next row also admits (−1599104896, 1162785536).

### Forward example and discriminating evidence

For each tight pair, the checker solves for a Q row perpendicular to the recovered X row using the two face differences. It normalizes the row to the X length, completes an orthogonal basis in each orientation and tries a finite grid of two shared translations. It rounds source components once to binary32 before replaying the projection. No vertex receives an individual adjustment.

The first pair yielded examples in both orientations. Each preserved final source X and Z, kept all marked positions in the recorded box, rejected faces 592–607 and produced the [three recorded pairs](EVE_DECEMBER.md) in order. The second pair had no hit in this search. The search is incomplete. A miss does not exclude a pair.

For a fuller copy of this same event, use the [binding and last-point check](EVE_LAST_VERTEX.md#optional-comparison-on-existing-evidence) first. The example predicts **7E5A6880 at 0EC59EE0**. For the same emitter the signed +22C word must be in **1599101762–1599101888** and +228 in **1280791362–1280791488** to reproduce these rounded scales after subtracting one. Those are test intervals, never settings or patch values. A mismatch challenges this example. A value outside the three last-X predictions challenges the broader affine model at the stated tolerance.

## Not verified

No live child ID, point binding, dimension pair, transform, frame selection, historical allocation contents or first bad write. The example was fitted to the incident. It cannot establish that an uninitialized record caused the crash. Only 00528DCA was observed. The [second lookup at 00528DDF](EVE_CONTEXT.md#two-adjacent-slot-reads) remains a replay prediction. No game launch, configuration edit or fix.

## Assumptions

The two-visit archive candidate, unchanged prepared IDs, same marked group and transforms in prepass and emission, retained x87 payloads, 24-bit projection and low-dword conversion. The affine exclusions require one transform for the marked positions within the chosen error. The stretch comparison additionally requires uniform scaling. Blending, independent deformation, an altered binding or another traversal could break these assumptions.
