# December 608 · forward replay with the renderer's angle table

## Verified

**One synthetic pose reproduces the six saved box endpoints exactly.** Using that box and the saved receiver context, the replay also matches face 608, the final X and Z source coordinates and the older polygon. This addresses the box mismatch in the [earlier continuous fit](EVE_BLEND.md). The parameters are fitted. The pose is a consistency check for the [two-visit hypothesis](MODEL_REMAP.md), with no runtime identification.

Run the [two baseline readers](EVE_DECEMBER.md#results) first. From the lane root run the following offline checks.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --pose
python -B Docs/stability/clip_image.py --trace
python -B Docs/stability/clip_replay.py
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

### Results

| Check in [clip_pose.py](clip_pose.py) | Result |
| --- | --- |
| Near and far group endpoints plus the first face's third vertex | Constant across 171 parent frames, one child frame |
| Group corrections | Both select ticks (0, 49152, 0) before transposition |
| Child scratch | The group matrix, descriptor rotation and full local transform compare equal component by component |
| Parent at 64 × 64 | 337 marked positions, six exact binary32 endpoints, only face 591 of 592 matches the earlier ordered pairs |
| Local sensitivity | One of 81 combinations of angle and draw offsets in {−1, 0, +1} matches all six endpoints with fraction and translation fixed |
| Child at fitted scales | All marked positions strictly inside the parent box. 592–607 rejected on X. Face 608 references 357–359 and matches all six signed components |
| Last point | Source X and Z match the conditional x87 reconstruction. Projected X matches 7E5A6880 |
| Same child at 64 × 64 | Every marked projected component lies between 53 and 84 |

The last control isolates the scale change. The modeled source coordinates are ordinary. The scale multiplication and low-word conversion produce the extreme signed values. This supplies an input to the [clip replay](DECEMBER_CAUSE.md). EDI is a valid zero-based ordinal for this visit. The upper clip reads it as an address at 00528DCA. Changing only the first point lookup still predicts the corresponding edge-three read at 00528DDF.

### Recovering the group correction

1. The loader orders the first face's references at 0051C643–51 and maps them to the unique vertex and the two [shared endpoints](EVE_ATTACHMENT.md) at 0051C81C–89B. Use coordinates (−Y, Z, X) and preserve face winding. Subtract the near endpoint to form the edge to the far endpoint. Normalize the face cross product, with the X and Z squares added first at 0051CC2C.
2. For edge (x, y, z), yaw is −atan2(x, z). Rotate the edge and normal about Y. Pitch is −atan2(y, z′). The final angle is −atan2(−nx′, nz′ sin(pitch) + ny cos(pitch)). The sign constant at 005C2DC8 is −1. The three stores are 0051CCF9, 0051CD7C and 0051CDB7. The first angle passed to the builder is negated at 00501A13.
3. The paired lookup at 005BA890 uses the saved multiplier and bias. Subtract the bias word from the rounded sum's bits and retain the low 16 bits. Use the two quadrant bits to reflect and sign the 16,385 captured entries. The corrected groups amount to a quarter turn. The method at 005BC200 swaps three off-diagonal pairs. Multiplying the transposed group by the descriptor rotation permutes and signs rows.
4. For row vectors the full descriptor product is (Z × X) × Y. Its last row gives the sine of X in column 1. The ratios of entries (−20, 22) and (−01, 11), using zero-based row/column labels, supply the other angles on the positive-cosine branch. The rounded child ticks (8892, −22968, 23069) regenerate the saved rotation at 007AEA00. The replay uses the translation from 007AE9C0 and checks the resulting matrix against 007AE8C0.

### How the new example was fitted

The [previous fit](EVE_BLEND.md) suggested frames 26 → 27 and file face 20. Undoing the group rotation moved the search to descriptor tick values near (1135, 19146, −1821). A local continuous least-squares estimate used parent widths, child X differences, Y−Z differences and the attachment plane. Rounding the estimate gave ticks **(1135, 19145, −1820)** and size draw **30573**. These inputs are synthetic. The reader repeats the forward calculation and local controls, not the optimizer.

For that discrete choice, a local search over blend fractions and binary32 translations found a match at **0.71646** with translation (4118.11669921875, 1662.5167236328125, 4786.68212890625). The uniform parent scale is 16 times the [script example](EVE_REGISTRATION.md). The reader transforms every marked parent position to recompute the extrema. It calls the independent [receiver check](clip_dispatch.py) on the resulting box and the captured exception copy. This checks X using reciprocal width and the translation bound. The captured SSE lanes still supply translation and transverse terms.

The child uses the [rounded face basis](clip_parent.py) divided by 16. A fit to the child origin followed by a local search on an illustrative 15-bit grid gave weights 5610/32767 from C toward B, then 4038/32767 toward A. No claim that the game generated those weights with a random draw. A single combined transform applies to all child positions. The projected integers and extrema were constraints in the search. The earlier polygon was held out.

### What to look for in the missing queue

For the fitted positions only, the surviving [scale sets](EVE_CONTEXT.md) reduce to one rounded scale per axis. Each has a spacing of 128 and odd significand. Both halfway ties round away. Each raw interval therefore includes 127 signed dimension words after accounting for subtracting one.

| Child field | Rounded scale | Inclusive raw range | Individual archive matches |
| --- | ---: | --- | ---: |
| +228 Y | 1280791424 | 4C575342–4C5753C0 | 18 |
| +22C X | 1599101824 | 5F505B42–5F505BC0 | 10 |

Across all 1,063 manifest-verified members of original.zip (78,797,051 bytes), the search found **zero** adjacent Y-then-X matches at any byte alignment within a decompressed member. This rules out a direct unchanged eight-byte copy from those member contents for this example. The minidump omits the relevant queue page. A normal root write gives equal dimensions, inconsistent with this pair unless another write intervenes.

The [native reader](../../Native/assets.hpp) also suggests a narrow test of transformed texture bytes. The archive scan already includes the original packed planes. Reversing the red and blue channels across the 304 top-level 888 and 8888 planes (3,361,904 pixels) found zero pairs. Inserting the separate raw mask as the high byte for the 87 files in 8888 format in both color orders also gave zero. A synthetic two-pixel test checks a positive hit split across planes. The native reader's binary alpha output cannot give high bytes 4C and 5F in aligned pixels. This comparison does not establish the original engine's runtime texture layout. Other decoders, smaller mip levels after conversion, separate writes, allocator history and generated data remain open.

## Not verified

No live parent or child identity, pose, dimensions, attachment weights, queue owner, first bad write or configuration trigger established. The example cannot prove that shadows caused the incident, or that this fit is unique. No game execution, patch or fix.

## Assumptions

The preserved archive matches the submitted assets, the modeled visits and groups are correct, the scratch belongs to this draw and the last-point and older-polygon attributions hold. Assume the uncached transform path with an identity root packet, saved precision and script scale model. Host trigonometric functions approximate x87 transcendentals. The table lookup and child matrix provide numerical checks. Equal comparisons of float components treat signed zeros as equal.
