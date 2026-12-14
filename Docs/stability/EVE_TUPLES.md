# Why face 608 reaches the upper lookup

## Verified

**In the fitted draw, local point 18 is the only used child point whose X becomes negative.** Its projected value 2,149,720,320 is 2,236,672 above the signed 32-bit boundary. Keeping the low dword gives −2,145,246,976, exactly the third X saved at 001AF828. The first emitted triangle containing that point is 608. Its first two X values both exceed 127. Edge one rejects and edge two spans the lower and upper limits. This explains the order in the [clip replay](CLIP_REPLAY.md) under the [pose assumptions](EVE_POSE.md).

The ordinal comes from saved EDI beside the pointer slot. The upper copy at 00528DC2 reads the adjacent word and 00528DCA follows it. The coordinate calculation explains how execution can get there. Correcting only this first lookup in the arithmetic replay moves the predicted ordinal read to edge three at 00528DDF.

### One-axis controls

Hold the 592 root faces, 36 child faces, pose, 64-wide target and clip bound 127 fixed. Ordinary scale is 63 after subtracting one. Fitted rounded scales are 1,599,101,824 for X and 1,280,791,424 for Y. These are computational controls only.

| Child X | Child Y | Exact X / Y components at 608 | Faces reaching upper X independently | First predicted ordinal read |
|---|---|---|---:|---|
| Ordinary | Ordinary | 0 / 0 | 0 | None |
| Ordinary | Fitted | 0 / 3 | 0 | None |
| Fitted | Ordinary | 3 / 0 | 5 | 608 edge 2 at 00528DCA |
| Fitted | Fitted | 3 / 3 | 5 | 608 edge 2 at 00528DCA |

All five candidates, 608, 611, 621, 626 and 627, use local point 18. Only 608 is observed at the fault. The other four are independent geometric checks. The minimum fitted Y across the used child points is 1,081,390,848. Every fitted child triangle lies above the inclusive Y limit, yet the horizontal code can still reach the bad lookup. A Y rejection alone would miss the fitted-X/ordinary-Y control.

### All signed child widths for this pose

The [axis check](clip_pose.py) partitions raw signed +22C words before subtracting one. The modeled normalized X is clamped to [0,0.99] with binary32 rounding. Product magnitude is monotone in the magnitude of the rounded scale and remains below 2³². For positive widths the decision changes only when X reaches 127, passes 127 or reaches 2³¹. Two X values above 127 reject, while an upper crossing fixes their order, including equality at 127.

For nonpositive widths the reader uses key 1 minus the width, applies the negative sign after truncation, and checks magnitude thresholds 1, 2³¹+1, 2³²−127 and 2³²−126. It compares the resulting edge decisions and negative IDs to direct signed projections at 146 distinct endpoints and midpoints across 30 positive and 22 nonpositive bands. This is a partition of the input domain, with sampled cross-checks.

| Predicate | Inclusive raw widths in decimal |
|---|---|
| Any upper X on any emitted face, testing each independently | −1,775,049,918 through −1,597,438,143, 96 through 106, or 1,597,438,018 through 1,775,049,793 |
| First predicted lookup on 608, edge 2 at 00528DCA | 1,597,438,018 through 1,603,937,345 |
| Only local ID 18 has negative X among used child points | Same interval |
| Match all three saved X values | 5F505B42 through 5F505BC0 in hexadecimal, the narrower [127-word fit](EVE_POSE.md) |

Width 96 is an important control. It also predicts 608 at 00528DCA, on **edge one**. It fails the observed edge-two sequence and the saved coordinates. No nonpositive width gave that edge-two signature in this pose. Other poses may differ.

### Could a tuple index have supplied the point ID?

[Group preparation](MODEL_REMAP.md) uses two numbering systems. A tuple pairs a vertex ID with two texture coordinates. A vertex can appear in several tuples. The [image check](clip_tuple_image.py) covers both arms of the group builder, including the reuse branch after the return instruction.

| Stage | Image evidence | Allocation or store |
|---|---|---|
| Temporary buffer | 0051CFB7–D1 reads signed model +8C | 36 bytes per model face, shared across groups. ESP+24 before stack cleanup becomes ESP+1C. |
| Per-group restart | 0051CFE4–0051D013 | ESI resets to zero. Group +20 gets six bytes per group face. |
| Three corners per face | 0051D028–E6 and 0051D141–50 | Each path writes one word index. A miss appends one 12-byte tuple. A hit uses the earlier index. |
| Publication | 0051D0EC–11A | For T tuples, request 12T bytes at +1C, store T at +10, copy 3T dwords and zero trailing bytes. |
| Release | 0051D12C–36 | The temporary pointer is released after the group loop. |

With valid group membership, T ≤ three times the group face count. The largest group therefore fits even if every corner is distinct. Across the 113 manifest-matched models the [finite UV replay](clip_tuples.py) produced 25,744 tuples in 413 groups from 84,486 corners. The largest group after reuse had 965 tuples. No group filled the model scratch allocation. Flushing subnormal texture coordinates to zero changed zero index lists. The archive model predicted no generated faces.

| Conditional visit | Scratch bytes | Tuple counts by group | Selected group | +20 / +1C bytes |
|---|---:|---|---:|---:|
| Root | 21,384 | 28, 398, 4, 96 | 3, last emitted root group | 480 / 1,152 |
| Child | 1,368 | 4, 36 | 1 | 216 / 432 |

At 608 the child group ordinal is 16 and the file face is 18. The predicted three words at **group +20 buffer offset 96 decimal** are 15, 16, 17. Tuple records in the +1C buffer at decimal offsets 180, 192 and 204 predict IDs 16, 17, 18. Adding 341 gives 357, 358, 359. Each observed pair matches only the corresponding local point among the 31 fitted points. Substituting the three tuple indices directly gives **zero of three** ordered pair matches. The next face predicts tuple 19 for local ID 17, which also occurs in tuple 16 at 608.

The preserved dump has no complete aligned match for either predicted array from either selected group within a single memory descriptor. A split array, missing pages, changed UVs or different construction can defeat this test.

### Could old tuple bytes supply the two dimensions?

The [reuse check](clip_tuples.py) reconstructs the written prefix of each model's temporary buffer. Each group starts at byte zero and can leave earlier bytes above its own length. Unwritten space stays unknown. Testing dword-aligned eight-byte windows found no fitted Y then X pair in 41,817 index windows, 76,821 tuple windows or 61,717 final scratch windows. The counts overlap by construction.

One predicted scratch request was at least as large as the 44,804-byte queue. If the queue reused that exact start address, the dimension pairs for candidate records 1, 2, 3 and 5 would start 1,116, 1,676, 2,236 and 3,356 bytes from the block start, including the four-byte prefix. All four pairs would fall within written data. None fits. This tests intact contents only. It says nothing about allocator selection, intervening writes, partially overwritten pairs or unknown tail bytes.

### Reproduction on EVE

Run the [two default readers](EVE_DECEMBER.md) and require a complete census. Then run these read-only checks in the stability worktree.

```powershell
python -B Docs/stability/clip_image.py --trace
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --pose --queue
python -B Docs/stability/clip_replay.py
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

## Not verified

The fitted pose, live child slot, runtime tuples, actual dimensions and first writer remain unconfirmed. No application change, game run or fix. The additional upper edges do not predict later execution after a fault.

## Assumptions

The two-visit model, original face order, finite unchanged texture coordinates, modeled merged IDs, stable fields and frame, 24-bit round-to-nearest arithmetic and low-dword conversion all hold. The edge survey tests X decisions in isolation with the established caller layout. It does not simulate a complete rasterizer, later Y processing, callbacks or memory faults elsewhere.
