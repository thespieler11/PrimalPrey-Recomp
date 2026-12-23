# December 13 · from object submission to shadow input

## Verified

**All three position loops use one matrix per invocation.** The same 24-byte stream feeds box construction and projection. I found no ordinary write back to the original XYZ values in the two reviewed group-processing sections. The later projection reads the child's dimensions independently. The [upper copy error](DECEMBER_CAUSE.md) still explains the read through saved ordinal 608.

### Position writer

In the first submission arm at 00501660, EBX is parser +47218's pointer plus 100 hex times the depth. The unsigned depth check admits 0–3. The position matrix starts at EBX. The second matrix at EBX+40 transforms the other triple. The two matrices are distinct from the projection matrix forwarded through the later shadow traversal.

At 00501E37 the code reserves the mesh's signed vertex count. At 00501E40–64 it saves the current +4735C cursor at ESP+3C and computes parser +47364's base plus 24 decimal bytes per position. The three branches all pass EBX to the same method at 0079E0C4 and advance by 18 hex per vertex.

| Branch | Position call | Bytes 12–23 |
| --- | --- | --- |
| Nonzero finite +BC and another frame at +6C | 00501EF3 | Second interpolated triple transformed at 00501F57 |
| Single frame path, object flag 10 hex set | 00502004 | Constants (0, 1, 0) |
| Single frame path, flag clear | 0050209B | Second triple transformed at 005020E4 |

The first branch uses the captured subtract, scalar multiply and add targets to form current + weight × (other − current). If both frames are identical and the weight finite, it gives the current positions. The [archive candidate](EVE_SELECTION.md) has one frame. All three paths take the same position inputs in that case, assuming valid frame references. At 005BB87F–85 the helper writes eight bytes and four bytes, leaving the next triple separate.

The two uncached attachment paths pass the same scalar three times to the scale builder at 00501A3A–3D or 00501C57–5F. The simpler branch does the same at 00501D86–89. An incoming matrix can still carry nonuniform scaling. The cache-hit path at 00501B45 can reuse an earlier matrix.

The parent has multiple ways to supply that incoming matrix. Three branches build an equal-axis scale before the child call. The frame scalar is at +24 within a 40-byte entry of the frame's +14 array. On the interpolating route the numerator is current + weight × (other − current), using frame pointers +68/+6C and weight +BC. The denominator is the object's +B8. The two columns below give the division sites, in hex.

| Scale call | Current frame | Interpolated | Additional case |
| --- | --- | --- | --- |
| 005042CC | 00504258 | 0050412B | Uses the requested entry at +62 |
| 00504885 | 00504865 | 00504849 | If the signed +10 index is −1, 00504871 supplies 1.0 directly |
| 00504ADA | 00504A66 | 005049CA | The alternative jump at 00504915 goes to the direct copy |

The corresponding products with the parent scale are stored in the submission packet at +84. The direct branch at 00504B71 copies the parent matrices. A literal unit scale going through a matrix builder and an unchanged matrix copy are separate paths. Recursion depth alone does not identify the scale.

### What survives to the shadow pass?

- At 00502ED5–F6 the queue copies **the incoming matrix** from the submission argument +4 to record +14. The uncached paths compose it with the local transform to obtain the matrix at EBX. A direct comparison of record +14 to the final world transform would therefore be misleading.
- At 00502FEE–F5 the saved cursor goes to record +98. The [control-flow check](clip_records.py) finds one required cursor advance at 0050308C and one optional advance at 00503320 between parent append and the first direct child call. Each uses the mesh vertex count. Neither can repeat in that segment. The growth helper at 004F3190 copies the old capacity × 24 bytes before republishing the base at 004F321A. An offset can survive that move.
- In 0050211C–00502DCB, 66 explicit indexed stores use the separate +47358 stream, six each use +47290 and +4728C, and three use +47340. In 00503155–00503F8A the counts are 66, 10, 6 and 5 respectively. The additional store at 00503155 writes +0C at the advanced cursor. The check drops base-register provenance on jumps, branch targets, calls and register clobbers. It counts explicit writes with register bases other than ESP and EBP. It cannot exclude aliases or arbitrary callee effects.
- In the additional pass, 00503129–4D computes separate pointers for the advanced cursor and saved original cursor. At 00503229/3F and 005033E4/FA the code scales the original second triple and adds it to the original position, writing the result at the advanced cursor. The original +98 remains the input used at 00512CA7 and 005125A3.

### Captured local transform

The [stream reader](clip_stream.py) checked nine method pointers. Both matrix-building sequences starting at 00501A72 and 00501C94 use the same temporary addresses. Applying the 005BCAD0 composition order to the saved matrices reproduces every output below byte for byte, including signed zero. All addresses are hex.

| Pushed input | EDX input | Destination |
| --- | --- | --- |
| 007AEAC0 | 007AEA80 | 007AE980 |
| 007AE980 | 007AEA40 | 007AE940 |
| 007AEA00 | 007AE9C0 | 007AE900 |
| 007AE940 | 007AE900 | 007AE8C0 |
| 007AEA80 | 007AEA00 | 007AE880 |

007AEA40 has diagonal (16, 16, 16, 1). The linear part of 007AE8C0 has maximum stretch below 16.000002, using the largest absolute row sum of its Gram matrix to bound squared stretch. The final composition at 00501AD7 or 00501CF9 also requires the **incoming** matrix, which is absent.

### Replay with the actual operation order

The loader at 004F2C99 and 0051DE40–CF maps each archive triple to (−Y, Z, X). With binary32 rounding after each operation, 005BCAD0 adds the first two products, then the third, then translation. The point helper 005BB840 pairs the third product with translation **before** adding the two partial sums. A synthetic cancellation test distinguishes the orders.

Using the [previous fitted scales](EVE_SELECTION.md) 1599101824 and 1280791424, the new replay fits the missing incoming matrix, rounds it to binary32 and recomputes both stages with the recorded local matrix. Both orientation examples reproduce all six corner components, 16 earlier X rejections, the final source X and Z and the conditional last X word 7E5A6880. The two fitted incoming first-row lengths are 1.27334424 and 1.27325935. Changing only the modeled dimensions to 64 × 64 returns the 54 marked components to 53–84. These fits vary a shared matrix, with no individual vertex adjustment.

### Discrete scale and parent box

**Both examples survive the script scale constraint. Neither reproduces the parent box on a stored frame.** The first check asks whether the child alone can generate the recorded values. The second also requires the parent and child to agree on one attachment matrix. It is a stricter check of these two examples only.

The [stream reader](clip_stream.py) reuses the original direction and translation search parameters. For each orientation it chooses the [archived scale](EVE_REGISTRATION.md#what-selects-the-scale-and-group) nearest the earlier incoming first-row length. It normalizes the target X gradient to 16 times this scale, solves the transverse directions again and inverts the local matrix. It then makes the incoming columns orthogonal, preserves handedness and applies the chosen scale **before** binary32 rounding. It recomputes translation using those rounded columns. No per-vertex offsets were fitted.

| Synthetic draw | Scale | Determinant sign | Smallest child gap to any box side | Parent X fits | Parent X and Y fits | Smallest maximum span error |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 30583 | 1.27333903 | + | 7.117188 | 15 | 0 | 0.0911489 |
| 30576 | 1.27325368 | − | 5.641357 | 13 | 0 | 0.1387098 |

Both child replays match six corner components, final source X and Z, all 16 earlier X rejections and final projected X 7E5A6880. Both 64 × 64 controls give 53–84. Since the marked child positions are strictly interior on **all three axes**, the parent must set every box limit under the two-visit assumption.

The [optional parent check](clip_parent.py) covers 171 stored frames × 594 possible face selections per example. Leaving out the two-face group for the 592-face root visit gives 337 marked IDs. It tests even the two omitted faces as potential attachment choices. It uses the following constraints.

1. The face builder normalizes N = (B−A) × (C−B). At 005046C0–72C it takes T along (Nz, 0, −Nx), or (0, 0, 1) if both horizontal components vanish. The three linear rows written through 005047F9 are T, N × T and N. All 101,574 rounded bases have determinants within 0.00001 of +1.
2. 00504885–8E0 scales this basis F, adds the weighted attachment translation, then composes with the parent matrix P. For a unit frame numerator and parent +B8 of 16, the incoming linear block I satisfies I ≈ (F/16) P. The check reconstructs P ≈ 16 F⁻¹ I. It uses the rounded basis and a numerical inverse. Translation cancels from widths, so changing the two attachment weights alone cannot repair a width miss.
3. For each axis compare the maximum minus minimum over marked parent points with the saved width. The tolerance is 1/64, allowing 1/128 per endpoint. The table minimizes the largest absolute axis mismatch. Early exit only skips axes that cannot improve that minimum or the cumulative pass counts.
4. A change of length d in one column of I moves its predicted width by at most 5.82865 × 16 × 2 × d. The factors bound the parent diameter, inverse scale and inverse basis stretch respectively. The checker requires the Frobenius norm of every inverse to be at most 2. A stored-frame fit must change at least one column by more than 0.000404 or 0.000659 respectively under the same error allowance.

The negative orientation is useful as a control. With identity root input, ordinary rotations and positive scales, the positive orientation is the one to pursue. The three axis builders at 005BBEE0, 005BBF20 and 005BBF60 place equal diagonal values and opposite off-diagonal values in their active planes. Their nondegenerate plane determinants are sums of squares. Transposition at 005BC200 preserves the sign. A negative incoming determinant would require a sign change elsewhere.

The [broader parent check](EVE_PARENT.md) uses the four X anchors to vary the incoming columns continuously within stated bounds. It tests whether the inferred attachment can lie on the face after the width checks.

Run the [two EVE readers](EVE_DECEMBER.md#results) first, then use the following from the lane root. The slower `--parent-fit` includes `--selection`.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --parent-fit
python -B Docs/stability/clip_image.py --trace
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

## Not verified

The draws are synthetic. The parent check covers the two specific incoming matrices, ordinary face attachment and stored frames. It leaves open a different matrix, a blended parent frame, a different visit history or an earlier scratch owner. No failure in the archived geometry has been established.

The scratch matrices have no owner or timestamp. They could belong to a different object. The parser's matrix pointer at 0F6C7260, cursor at 0F6C73A4, stream pointer at 0F6C73AC and queue page are absent. The examples do not establish the actual upstream matrix, child ID, stale fields or first bad write. No game execution, patch, capture or fix.

## Assumptions

**Conditional incoming scale check.** Assume the local scratch belongs to the candidate, one affine map applies and the 1/128 source-unit error budget also covers composition, point evaluation and storage. For each X scale, subtract the maximum X-gradient perturbation of 0.744315 from its fitted length and divide by the local stretch upper bound. This bounds the length of the incoming matrix's linear X column from below. No uniformity is required.

| Rounded X scale | Conservative lower bound | Conservative upper bound |
| ---: | ---: | ---: |
| −1599104896 | 1.31869 | 1.41174 |
| −1456349696 | 9.27734 | 9.37039 |
| 1599101824 | 1.22673 | 1.31978 |

A pure incoming rotation and translation would fail all three. With matching heap evidence, first verify the resolved child. Then test its record +14 column using floats at +14, +24 and +34. Use the cached-matrix caveat above. An incoming norm near 1.273 would meet the third bound alone.

**Could the parent have copied its own matrix unchanged?** Under these additional conditions the answer is no. For the upper bounds, add the gradient margin and divide by a lower bound on the local matrix's smallest stretch. The checker takes the square root of the smallest diagonal entry minus the sum of absolute off-diagonal entries in its row, minimizing that difference over all rows of the Gram matrix.

1. For all three scales, every marked child X interval lies strictly inside the saved box. If prepass and emission have exactly the same two visits, the two X extrema must come from the root. The recorded width is 98.149169921875.
2. The largest frame-box diagonal across the candidate root's 171 archived frames is 5.828643441 rounded. This bounds every within-frame pair distance, including omitted vertices. A shared convex interpolation between frames cannot increase that bound by the triangle inequality. Include any interpolation error in the same per-axis allowance.
3. Subtracting two endpoint errors of 1/128 each and dividing by the diameter bound requires a root X column length of at least **16.83642**. Even the largest child incoming upper bound is **9.37039**. A direct copy at 00504B71 cannot satisfy both. Prioritize the three ratio paths if the assumptions hold. A different scratch owner, extrapolation, a cached transform or an older duplicate record changes this test. This does not select any one ratio path.

**Conditional slot check.** The [append order](SHADOW_QUEUE.md) and six-slot extent leave only slot 5 after root 4. This applies if both appended during one direct traversal, the root made one request, and the child's first matching key is this fresh append. A duplicate can resolve to an earlier slot. For this exact event, check the list pointer at 0E8B7950 and the first signed ID before using any slot-5 prediction. If it is 5 and the current traversal is established, subtract root +98 at 0E8B796C from child +98 at 0E8B7B9C. Expect 341 or 682 decimal positions under the archive counts, intact cursor and no intervening submission. The candidate incoming column is at 0E8B7B18, 0E8B7B28 and 0E8B7B38. The [dimension check](EVE_CONTEXT.md#does-allocation-clear-the-queue) remains independent.
