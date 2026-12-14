# December 13 · testing the last point against face 608

## Verified

**Four additional bytes could distinguish the 26 candidate X scales.** The archived dump lacks those bytes. The calculation uses three stale floating-point payloads and the [receiver evidence](EVE_CONTEXT.md). It does not depend on a particular model name.

### From the emitter to the saved ordinal

The [image trace](clip_image.py) and ENGINE's [submission notes](../../AGENT_COMMS/lanes/engine-findings.md) agree on the calls. There is an important difference between the two count arguments.

| Step in the 2× path | Operand | December evidence |
| --- | --- | --- |
| 00512A9B invokes the emitter | EDI points, EBX faces, separate point and face cursors | Produced 372 and 628 at 001AF870 and 001AF860 |
| 00512AA7–AF binds points | **Capacity** at ESP+14, EDI | 372 at 001AF864, base 0EC59348 saved at 001AF80C |
| 00512AB8–C0 binds faces | **Emitted count** at ESP+10, EBX | 628 of 632, base 0EB75020 at 001AF86C |
| 00512ACF–E9 selects gather | Table held in EBX across a conversion, receiver loaded again | Saved table 005C56A4. Fault receiver 1159D310 |
| 00529A09–4F gathers corners | One face base and one point base loaded per face | 001AF840 holds 1C80 hex, the offset of face 608 |

The two point counts agree. A short point fill hidden by the capacity argument would require an additional failure of the cursor or storage assumptions. The four unused face slots are beyond the submitted count. Neither difference makes ordinal 608 invalid. The caller frees the buffers at 00512AF1 and 00512AF7 only after the gather returns.

The renderer is loaded separately for each setter. Both setters are straight-line stores. The local [conversion routine](EVE_CONTEXT.md#conversion-implementation) between binding and gather writes stack locals and has no outgoing call. Inside the gather, the three indirect calls are clears, followed by a direct fill and its integer helpers. The [earlier audit](DISPLAY_RECOVERY.md#can-the-gather-switch-arrays-during-the-face-loop) found no ordinary rebind. This still leaves a changed receiver, altered storage or bad index possible. The [upper copies](EVE_CONTEXT.md#two-adjacent-slot-reads) independently account for how a legal ordinal became a read address.

### What survived the clears

In the corroborated stack context at 001AECAC, x87 TOP is zero. The legacy tag word is FFFF and the abridged tags are zero. **All slots are marked empty**. For slots 3–7 the ten payload bytes agree across both layouts at decimal offsets 56 + 10i and 236 + 16i. These are two representations of the same snapshot. Slots 6 and 7 contain zero significands with FFFF exponent words.

| Physical slot assuming entry TOP zero | Payload decoded as 80-bit | Candidate last arithmetic writer |
| --- | ---: | --- |
| 3 | 42.12811279296875 | 005125D8, source X times the X coefficient |
| 4 | 0.6628265380859375 | 005125DC, X after translation |
| 5 | −59.99748611450195 | 005125EA, source Z contribution to projected Y |

The first three loads take physical slots 7, 6 and 5. Two temporary products descend to 4 and 3. FADDP puts the sum in 4. The X product reuses 3. The next sum and translation both write 4. After the X store pops, the Y products use two exchanges and leave the Z term in 5 when FADDP writes 6. The final X and Y conversions use at most two stack positions on the reviewed route. The color conversion uses one.

The [static check](clip_image.py) tracks the physical destinations in the projection block and checks later operations and calls. Both captured clear pointers match the reviewed routines at 005BD800 and 005BD8F0. They use MM6 and MM7 and execute EMMS. The integer gather and clipping blocks have no further floating-point or MMX operations on the way to the fault. The static check does not establish entry TOP or guarantee retention of popped data.

### Independent arithmetic check

Slot 4 minus slot 3 gives **−41.46528625488281** exactly, the same Tx obtained from the box and the receiver register. The [reader](clip_tail.py) requires exact 24-bit significands, matching layouts and controls, both clear pointers, the expected counts and point base, and equality after rounded translation.

Under the assumptions below, monotone inversion over the box gives one binary32 X of **4134.83935546875** and one Z of **4792.60595703125** for the final source point. The possible projected Y before clamping ranges from 0.10200119018554688 to 0.5886650085449219. No Y coordinate has been recovered.

For each surviving signed rounded scale K, the last stored X would be the signed low dword of the truncated binary32 product of slot 4 and 2K. There are **26 distinct results**, none equal to any captured X of face 608. Under the joint model, ID 371 cannot be one of the three indices. For each K, all three face X values have unique source solutions. The lower-bound search checks the next binary32 value to exclude a plateau before narrowing. All 78 source positions differ. The minimum possible X span of these four vertices is 0.91650390625 source units. The tests forward-evaluate every triple.

For a common Y scale, the box extrema bound the last Y before narrowing to **115,651,528 through 2,389,729,792**. Only 2 of the 108 positive scales reach signed overflow at the upper endpoint. Narrowing above that threshold gives a negative value no closer to zero than −1,905,237,504. An ordinary last Y therefore conflicts with this model too. These are outer bounds. The source Y is unknown and intervening integers need not be possible.

### Does the earlier face order select a sign?

The [archive reader](model_counts.py) gives one conditional two-visit candidate after the rejected-607 filters. At child start 592 the first 16 emitted faces are exactly the first 16 of group 1, since 592 + 16 = 608. None references local ID 30, which maps to point 371 with base 341. The root uses a separate range. Thus the previous faces cannot constrain this point's sign by [earlier connectivity](CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces). The predicted face itself uses 357, 358 and 359, consistent with the exclusion. This does not confirm that candidate.

The [selection follow-up](EVE_SELECTION.md) uses marked positions from later faces as well. Three later faces reference the last point. Under one affine transform within 1/128 unit per coordinate, the box permits only three of the 26 last-X predictions.

### Optional comparison on existing evidence

Only for a fuller copy of **this exact exception**, add `--last-point` to the [existing --heap command](EVE_DECEMBER.md). The normal comparison still uses at most 52 distinct heap bytes. The option requires the same binding, three distinct in-range indices and three matching stored pairs before testing **0EC59EE0** = 0EC59348 + 8 × 371, for at most 56 distinct heap bytes total. The archived dump stops at the missing binding. Synthetic comparisons exercised every fit, an incompatible X, missing bytes and rejected lookups.

- A hit selects one rounded K, its possible signed dimension interval and a predicted X triple in gather order. Compare against the emitting child's +22C and its source stream independently.
- A miss challenges the combined hypotheses. It cannot distinguish another emitter, stale payloads, changed storage or a different arithmetic path.

## Not verified

No second heap-bearing snapshot, actual ID triplet, allocation contents, active dimension pair or first bad write. No game launch, patch, capture or fix. The possible later stop at 00528DDF remains a replay prediction.

## Assumptions

Balanced x87 with initial TOP zero, retained empty-slot payloads from the final emission, reviewed virtual and runtime paths, stable receiver and buffers, original box and pure X rotation, 24-bit nearest rounding with low-dword conversion. Assigning the payloads to point 371 also assumes continuous point emission from zero. Relating that point to face 608 requires a common emitter scale. The two-visit model satisfies that condition if the ordinary root and final child explain the submission. Other traversals need their own check.
