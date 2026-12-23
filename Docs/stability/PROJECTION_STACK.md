# Can the archived stack test the child scale?

## Verified

**Skip the old matrix at 001AF938.** For a 64-row root the next call writes through its entire former stack location. There is a second route to a *candidate* translation from the same stack. It uses earlier operands and checks them against the two copies of the bounding box reported in the [producer notes](VERTEX_PRODUCER.md). No heap bytes are needed for that cross-check. Addresses and offsets below are hex.

### What gets overwritten

At 00513083–87 the caller at 001AFB18 pushes two arguments and calls the matrix builder. Saving EBP leaves 001AFB08. Alignment to eight leaves it unchanged. Subtracting 1EC and saving three registers yields **B = 001AF910**. At 00511903–0F the product goes to B+28. The copy at 00511A70/74 transfers 16 dwords to root+DC.

At 005128D0–00512970 the subsequent caller with ESP = 001AF850 builds a word table at ESP+B4 = **001AF904**. It writes the first k entries in a loop and clears the remaining height − k, with k obtained from root height times the fraction argument. For height 64 decimal and k in [0,64], the table covers 001AF904–001AF983. It consumes all of B+28..+67, including both translations, and the old maximum Y at B+68. A value looking like a float at 001AF968 is insufficient evidence even if nonzero. The heap copy remains absent from the archived dump.

### Which inputs could still be there?

| December addresses | Static source | Conditional use |
| --- | --- | --- |
| 001AFB30 and 001AFB48 | 00512E3D–00512EC7 | Two 24-byte copies of the prepass minima and maxima. The first tuple is built through 0079E0E4 and the second through 0079E0E8. |
| 001AF994 | B+84 at 0051177F–005117AF | Last of eight input corners. Bits 0, 1 and 2 at 00512ED5–00512F1F select the second tuple for all three components on corner seven. |
| 001AF988, 001AF9A0, 001AF9A8 | B+78, +90, +98 | Final maximum X, minimum X and minimum Y stored as binary64 from the corner loop. |
| 001AF9C8, 001AF9DC | B+B8, +CC at 005118CA–DA | Two diagonal binary32 reciprocal spans. The matrix here replaces an earlier translation matrix. |
| 001AFA08–001AFA47 | B+F8 at 00511704, 00511795 and 005118FC | View transform used for both the corner pass and final product. |
| 001AFAC8–001AFB07 | B+1B8 at 005118EF–F6 | Intermediate normalization matrix. Its last row is close to later call arguments and especially suspect. |

The call to 005118F6 uses the translation by negative minima and the diagonal reciprocal spans. The call at 0051190F passes the view on the stack and normalization in EDX. At both calls a push shifts the apparent +1BC back to +1B8. The SSE route through 005B9F0D places 005BB840 at 0079E0C4 and 005BCAD0 at 0079E060. At 005BB876–7C the two sums are (x·a + y·b) and (z·c + t). At 005BCB93–9F the final row is accumulated in a different order, with normalization translation last. For a diagonal normalization this gives, separately for each axis, **round(round(view translation × reciprocal span) + round(−minimum × reciprocal span))**. Combining the subtraction before the multiplications could change the result.

[Read-only headless review](CLIP_IMAGE.md#assumptions) and Capstone agreed on 672 new instruction starts in Box, View, Ramp, MathSSE, ViewPoint and Matrix. P-code confirms the stack offsets, table indexing and final addition. Other math implementations exist in the image. This is a conditional arithmetic route.

### Use on the existing incident only

Run the usual `python -B incident.py --lab "H:\Primal Prey Recomp\Lab"` on EVE. The [reader](../../incident.py) checks the pinned build and dump before using these addresses. It requires the outer return, completed corner loop and equal fraction copies at 001AFB10 and 001AFB64 in [0,1]. It verifies both boxes, corner seven and the affine last column. It transforms all eight corners, then requires exact agreement with the three surviving extrema and both stored scales. Degenerate spans and missing or inconsistent words suppress the inference. The code does not depend on the more exposed normalization matrix at 001AFAC8.

A successful check reports conditional Tx and Ty and applies the [translation exclusions](PROJECTION_PRECISION.md#two-more-dwords-if-the-point-data-matches). The joint test for 607 and 608 runs only if the [prior polygon checks](DECEMBER_CAUSE.md#what-can-the-original-minidump-still-answer) recover the specified three pairs in order. A failed common-scale test, together with valid local indices and unchanged point storage, would place a record boundary immediately before 608. A group change inside one record cannot change the point scale. No negative conclusion follows from an unavailable stack translation.

### Check the math dispatch first

**A pointer to another implementation suspends the SSE conclusions.** The [image check](clip_image.py) decodes the twelve address assignments in 005B9F0D–005BA105. The [incident command](../../incident.py) tests the following captured cells against them. It never follows the addresses. Missing cells leave the arithmetic conditional. Even twelve matches would only establish the saved selections at the fault.

| Cells | Expected targets in order | Role |
| --- | --- | --- |
| 0079E044, 48, 50, 60 | 005BBEA0, 005BC0A0, 005BC1B0, 005BCAD0 | Identity, translation, scale, matrix product |
| 0079E070, 80, 84 | 005BD190, 005BA6C0, 005BA890 | Rotation selection and angle helpers |
| 0079E0B4, BC, C4 | 005BB470, 005BB650, 005BB840 | Vector subtraction, scalar product with a vector, point transform |
| 0079E0E4, E8 | 005BDB10, 005BDB80 | Minimum and maximum |

P-code confirms the cell writes. I checked the two conditional x87 moves selecting extrema and both branches writing the angle pair. A changed cell in each of twelve synthetic trials suppressed the full, X-only and active-box comparisons. The original saved ordinal and projection counts remain independent of this dispatch. No captured cell from this table has been read on the Mac.

### Recover X without the view matrix

**Check 001AF9B0 even if the full view test fails.** The [reported direction](VERTEX_PRODUCER.md#call-path-and-producer) has zero X. Under the reviewed SSE dispatch, X then depends on just one source coordinate. Four old values outside the overwritten table suffice to try a reconstruction. Use the existing incident command. It compares the direction at 001AFBBC with **captured** 005FCE08. The private image on disk has a different initial vector, approximately (0.57735, 0.57735, 0.57735). Using that vector would invalidate this shortcut.

- At 005115F5 and 0051165B the two calls through 0059B4BC resolve to MSVCRT `_CIasin`. The second angle comes from direction X divided by the cosine of the first angle, with a clamp before the second arcsine. With zero X, ordinary arcsine and finite nonzero cosine, the second angle is zero. The last angle pushed first at 0051169B is also zero. The first is nonzero for the reported Y near 0.7071.
- On the path selected at 005B9F0D, 0079E070 points to 005BD190. The three comparisons set mask 01000000 hex for the first angle only. The branch at 005BD1DE reaches 005BD290. Its call at 005BD296 initializes an identity through 0079E044 and changes the Y and Z entries at +14, +18, +24 and +28. The X column stays (1,0,0,0).
- At 0051167A and 00511691, 005BB650 multiplies the direction by 256 and 005BB470 subtracts the result from the root's first three floats. The destination is B+A0, accounting for the pushed pointer. Call its X value **O**. Translation by the negated vector at 005116E8 followed by rotation at 00511704 gives view X = source X − O. The later diagonal scaling leaves the other two source coefficients zero.

With R denoting one nearest-even binary32 rounding, the [reader](../../incident.py) requires the completed corner pass and both active box copies. Let a and b be their X endpoints. It then tests the following former builder locals.

| Word | Required value |
| --- | --- |
| 001AF9B0 | O, finite binary32 origin |
| 001AF9A0 and 001AF988 | L = R(a − O) and H = R(b − O), stored as doubles with L < H |
| 001AF9C8 | S = R(1 / R(H − L)), the X reciprocal span |

Only on a match does it compute **Tx = R(R(−O × S) + R(−L × S))** and apply the [X grid tests](PROJECTION_PRECISION.md#two-more-dwords-if-the-point-data-matches). A conflict with a recovered full translation or corroborated register result suppresses the combined inference. This route needs neither the old view nor the final matrix, last corner, Y extrema or extended register save. It still depends on surviving locals. A failed reconstruction is inconclusive.

Ghidra and Capstone agreed on 138 more instruction starts. I checked the P-code for the scale, subtraction, mask branch and matrix writes. On a synthetic frame with no view and an X interval of [−400,−398], O = −399 reconstructed S = 0.5 and Tx = 200. Missing or inconsistent inputs suppressed the reconstruction. No new December words were available.

### Which source X values can reach all three spills?

**The same translation can permit one box and exclude another.** A common child dimension has to explain all three X values using binary32 source coordinates within the marked box. The normalized grid test alone can overstate what those coordinates can produce.

The prepass marks signed IDs via group +1C at 00512C54–62. For each marked ID, 00512CA3–CD reads X from parser +47364 using record +98 and a 24-byte stride. The emitter at 0051259C–C3 uses the same base, offset and stride. This bound requires the [prepared and emitted IDs](MODEL_REMAP.md#conditional-follow-up-after-the-52-byte-check) to agree and unchanged selection, stream and visits. An unmarked source or an invalid local index could violate the premise.

Under the pure X rotation above, define R, S and Tx as in the reconstruction. The other source terms vanish. At 005125D8–DF the emitter computes R(R(x × S) + Tx). Clamp that to [0,3F7D70A4 hex interpreted as binary32], giving u. For signed dimension D, let K = R(D − 1). The X spill is R(2 × K × u). On either sign, its absolute value is nondecreasing in source x. [The checker](clip_axis.py) orders binary32 bit patterns including negative numbers and searches for the first x reaching each [required magnitude](PROJECTION_PRECISION.md#one-conversion-test-can-exclude-both-x-dimension-signs). It requires exact equality for each corner. This admits any three coordinates in the box, even if the real mesh contains none of them.

- For Tx ≤ −8 or Tx ≥ 9 the [grid enumeration](clip_grid.py) supplies a finite list of candidate K values for both signs. The reader tests each one, reporting raw signed +22C intervals when at most twelve survive. Intervals include halfway cases only for an even rounded significand and respect the signed dword endpoints. Zero survivors exclude the combined model without heap data.
- On finer grids the reader makes no all-dimensions claim. A captured +22C can still be checked directly. The queue test applies the source restriction to the 24-bit calculation only. One missing X field with a possible Y stays unresolved.

I compared the search with direct enumeration in synthetic boxes. Each of the following has Tx = 200, O = a and only one grid-compatible K of −1,303,384,832. Both have a positive reciprocal span.

| Synthetic [a,b] | Binary32 X values tried | Result |
| --- | ---: | --- |
| [−400,−398] | 65,537 | All three reachable. Signed +22C must be −1,303,384,895 through −1,303,384,767 inclusive under these inputs. |
| [−4200,−4179] | 43,009 | Only corners two and three reachable. The closest first spill misses by 39,680. |

I independently scanned all 8,388,609 rounded scale magnitudes from 2³⁰ through 2³¹ for each sign in a local C arithmetic check. For each output I tried the floor and ceiling of the target divided by twice the scale on each grid, plus the clamp. Both implementations returned identical scale sets. For 15 through 20 fractional bits the positive counts were 0, 0, 3, 20, 208 and 1,541. The negative counts were 0, 1, 9, 55, 366 and 2,956. These counts precede the source test.

A third case with [300,303] and Tx = −100 reduced twelve grid candidates to three across both signs. These are arithmetic controls. No December origin, scale or model has been recovered here.

### Separate the polygons without estimating the origin

**The X endpoints alone can force a visit boundary.** Require both active box copies to agree, especially X at 001AFB30 and 001AFB3C against 001AFB48 and 001AFB54. If both X endpoints have the same nonzero sign and the larger magnitude is at most 32 times the smaller, the [published prior polygon](DECEMBER_CAUSE.md#what-can-the-original-minidump-still-answer) and 608 cannot come from one unchanged emitter under the assumptions below. This test uses neither a former builder local nor a bound on the origin. The [reader](../../incident.py) checks the direction, frame and available math dispatch as before.

- With **607 confirmed**, valid local IDs and separate unchanged visit ranges, 608 must begin a visit. This applies even with more than two visits. A group change in the same visit cannot change the dimension.
- With **607 rejected**, the last nonempty polygon can be older. Do not infer a boundary at 608. If the polygon came from this draw with exactly two visits and 608 in the child, use the [distinct final root IDs](MODEL_REMAP.md#what-if-607-was-rejected-in-x) subset.
- Missing or conflicting evidence, endpoints straddling zero or a ratio above 32 give no result from this test. The origin-based checks remain separate.

**Why this works.** Assume a common dimension, the reviewed pure X rotation, binary32 source positions inside the prepass box for both polygons, normal finite arithmetic or exact zero, nearest-even x87 precision of 24, 53 or 64 bits, and wide conversion retaining the low dword. Put u = 2⁻²⁴. A negative scale cannot produce 25 by wrapping since even the largest clamped product falls short of 2³² − 25. A positive doubled scale K must reach the [third X spill](PROJECTION_PRECISION.md#one-conversion-test-can-exclude-both-x-dimension-signs), 2,149,720,320, and K ≤ 2³².

Let p be the running product of source X and the matrix coefficient before adding Tx. The first two old outputs demand 25 and 26 after truncation. The third incident X needs a normalized value above 0.5005 even with maximal K. Clamping at the top can only increase the required pre-clamp input. Before rounding the addition, the two small p + Tx values differ by **less than 9.4 × 10⁻¹⁰**, and each differs from the large one by **more than 0.5**. To reproduce the bounds, enclose the small sums in [25 / (K(1+u)⁴), 27 / (K(1−u)⁴)] and the large one from below by 2,149,720,320 / (K(1+u)⁴). Four factors cover the addition, normalized spill, product and scaled spill. The [rational test](test_clip_axis.py) uses K ≥ 2,149,720,320 / (1+u)².

Translation cancels in these differences. All p have the same sign with magnitude ratio at most 32(1+u)/(1−u). The smallest magnitude must exceed 0.5 / (32(1+u)/(1−u) − 1), greater than 1/64. At 24 bits distinct products here are spaced by at least 2⁻²⁹. At 53 or 64 bits the product of two binary32 values is exact. Distinct source magnitudes differ by at least u times the smaller, so the product gap exceeds 9.6 × 10⁻¹⁰. Both gaps are too large. Equal products cannot give two different truncations.

I checked the inequalities with exact rational arithmetic and the reader with synthetic bounds [−32,−1] and [−33,−1] after removing the former origin. Only the first triggered this decision. The actual December bounds remain unknown here.

### If only the active box survives

**The two copies at 001AFB30 and 001AFB48 can still test X without any old builder locals.** When both translation checks fail for lack of usable operands, the reader tests the active frame and direction again. The X endpoints a and b must have the same sign and lie within a factor of two of each other. The additional assumption is that the unknown origin O has their sign and lies within a factor of two of **each**. It may be outside the box. This assumption is unverified. No conflict between recovered translations is resolved by this fallback.

For two binary32 values within that ratio, subtracting the smaller magnitude from the larger is exact. After alignment the difference fits in the smaller operand's 24 significant bits. Thus L = a − O, H = b − O and H − L = b − a. With S = R(1 / (b − a)), the final translation is R(R(−O × S) + R((O − a) × S)). Using just R(−a × S) can miss a candidate.

For u = 2⁻²⁴, the sum of the two product errors is bounded by 3u × |a × S| since |O| ≤ 2|a| and |O − a| ≤ |a|. Adding the final rounding gives **|Tx + a × S| ≤ (4u + 3u²) × |a × S|**. The [calculator](clip_axis.py) uses rational endpoints and retains every binary32 translation in the interval, including values some origins cannot achieve. It assumes ordinary normal intermediates or exact zero. For grids through 2⁻¹⁸ it takes the union of the source checks. A finer grid skips that enumeration. The [common-scale comparison](PROJECTION_PRECISION.md#a-much-tighter-check-if-face-607-is-confirmed) can still separate the older polygon when every possible translation fails its X condition.

For the synthetic [−4200,−4179] box, all six candidate translations failed the X test. For [−4600,−4577] one rounded scale survived even though Tx = 200 alone would exclude it. I checked the bound against 6,000 seeded forward evaluations covering both signs, adjacent endpoints, origins outside the box and factor-of-two ties. These examples do not describe observed positions.

### Recover X from a receiver point

**A second way to recover Tx needs neither the old origin nor any XMM registers.** Look for `Receiver X cancellation gives Tx` in the same incident command. This checks one source and its projected X from the geometry receiving the shadow. That geometry need not belong to the actor. The receiver and emitter use the same matrix pointer under the reviewed dispatch. These are conditional checks on overwritten stack space and shared globals.

**First require evidence of a completed receiver loop.** Slot +264 collects receiving faces after the root resets +214 at 0051307B. At 00511D1A, 00511E3D, 00511F97 and 00512104 the collector calls +290. Table 005C4AE4 maps that slot to 00510820. This method rejects an old count **above** 1E2 hex and otherwise increments it, admitting up to **483 decimal** entries of 32 bytes. The cap is unrelated to the 628 faces of the shadow caster.

At 0051317E the call through +26C uses two arguments. From 001AFB18 subtract the arguments, return, 1C hex locals and four saves to get **001AFAE0**. Require saved EDI = 0, ESI = root and EBX = parser at +0, +4 and +C. The later call reuses 001AFB04 for its return, overwriting the old receiver count. The 64-row table ends below these saves. The [reader](clip_receiver.py) instead reconstructs n from the following five words. In this table all multiplicative factors and increments are decimal. A and B are inferred starts of separate input and output allocations, never dereferenced.

| December address | Parser +47268 = 1 | Parser +47268 = 2 |
| --- | --- | --- |
| 001AFAF0 | B + 36n − 30 | B + 36n |
| 001AFAF4 | A + 32n − 12 | 32n |
| 001AFAF8 | 32n | A + 32n − 12 |
| 001AFAFC | B + 36n | B + 36n − 30 |
| 001AFB00 | 3(n − 1) | 3(n − 1) |

Each inner iteration advances the ID cursor by two and the source cursor by four from input offset eight. It runs three times. The outer updates at 0051235D–6E or 005124B6–C7 advance the record cursors by 32 and 36. The last base ID stays at three times the zero-based ordinal. These are two possible receiver data layouts, independent of the mode in the hunt setup packet. Require aligned, nonzero and nonoverlapping candidate ranges.

**Then read binary32 x at 007AE5C0 and q at 007AE580.** At 005122A3 or 005123FC the source X goes to the first global. At 00512310 or 00512468 the point call uses root+DC. Require captured method 0079E0C4 = 005BB840. At 005BB87F the low two output components go to the second global. A zero count skips the loops entirely. The earlier 005130F2–F8 store uses this same output location for the X coefficient of projected Y, zero for the pure X rotation. The checker declines zero and non-normal samples, including a genuine zero result. A nonzero match alone cannot date the globals.

For R = nearest-even binary32, check the former extrema and stored reciprocal S at 001AF9A0, 001AF988 and 001AF9C8. With p = R(x × S), the receiver requires q = R(p + Tx). When 4|q| ≤ |p|, the two addends have opposite signs and magnitudes within a factor of two. The difference is exactly representable. Require a binary32 Tx with **p + Tx = q exactly**. Otherwise do not use this inverse. A conflicting forward check against the origin reconstruction suspends the grid checks. Without the extrema the active-box fallback can still compare each possible translation with the receiver, subject to its extra origin assumption. An empty intersection is a conflict between premises. It does not exclude child dimensions.

Ghidra and Capstone agreed on 687 new starts. P-code confirmed the signed limit and final cursor stores. The [tests](test_clip_receiver.py) advanced both layouts independently for every count 1–483, rejected 484 and tested 5,000 seeded cancellation cases. Synthetic x = −399, q = 0.5 and S = 0.5 gave Tx = 200 after removing the origin. Changing q to 0.75 with the old origin present suppressed the inference. No actual receiver sample was available.

### A second check in the exception context

The earlier [AA observation](VERTEX_PRODUCER.md#numeric-check) is reason to check both save areas separately. The reader uses only the pinned **exception** context. In the 716-byte x86 layout, byte offsets in this paragraph are decimal. [Microsoft's context layout](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-wow64_context) and [SDK flags and sizes](https://raw.githubusercontent.com/microsoft/win32metadata/main/generation/WinSDK/RecompiledIdlHeaders/um/winnt.h) put the legacy save at 28 and the extension at 204. The [x86 minidump description](https://raw.githubusercontent.com/google/breakpad/main/src/google_breakpad/common/minidump_cpu_x86.h) specifies [FXSAVE layout](https://www.felixcloutier.com/x86/fxsave) there. The extension can contain another x87 control word, MXCSR at 228 and XMM0 starting at 364. The reader requires the appropriate flags (08 and 20 hex), rejects fill patterns and reports disagreements. The 24-bit projection model requires precision and rounding fields both zero. Other exception values warrant reviewing that assumption. They cannot establish the earlier precision.

**Why inspect XMM3?** On the SSE route, the final receiver transform may leave the very two missing words in the exception context. This is testable even if the stack view was reused.

- At 0051317E slot +26C matches 005121B0. The two nonempty receiver loops pass root+DC to 0079E0C4 at 00512310 or 00512468. The SSE selection at 005BA057/5C assigns 005BB840. At 005BB86F it loads the last matrix row into XMM3 and leaves it there. Its first two components would be Tx and Ty at **context bytes 412–419 decimal**. The earlier corner pass also calls this helper with a different matrix.
- The check requires broadcast XYZ in XMM4–6, duplicated Z,W in XMM0 after 005BB882 and final components 1,0,1,1 in XMM0–3. For independent corroboration it compares **0079E0C4** to 005BB840, **007AE5C0–C8** to the three broadcast values and **007AE588** to the duplicated output Z, if those globals are captured. Without the global matches a register pattern alone never drives the grid check. If corroborated registers conflict with the stack result, the reader withholds the inference.
- The SSE probe at 005B822F–40 requests flush-to-zero through MXCSR bit 15. The gather calls 0079E0D4 and 0079E0D0, assigned 005BD8F0 and 005BD800 on this branch. These clears use MMX and EMMS, leaving the XMM registers alone. The emitter's arithmetic uses x87. Intervening surface and allocator calls and the imported conversion remain possible clobbers. There is no preservation guarantee.

Ghidra P-code confirms the 16-byte load from matrix+30 and the high-to-low copy in XMM0. Ghidra and Capstone agreed on 299 new starts across six blocks. The tests included an artificial context with an AA legacy word and separate flagged extension, missing globals, conflicting operands and a filled extension. Actual extension availability is unknown.

## Not verified

No stack bytes were available here. The ray and surface preparation calls through +264 and +26C, their callees and other stack reuse can disturb any of the former locals. The reported two tuples alone do not establish a view matrix, translation or emitter. No runtime math dispatch or precision was observed.

## Assumptions

Pinned incident frame, matching static virtual targets, finite ordinary components, 24-bit nearest-even arithmetic and unchanged inputs between prepass and projection. A mismatch or missing data leaves the translation unknown. Even agreement cannot authenticate stale memory. Prefer direct matrix evidence if available. The [52-byte decision](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve) still distinguishes valid extreme points from invalid indices more directly.
