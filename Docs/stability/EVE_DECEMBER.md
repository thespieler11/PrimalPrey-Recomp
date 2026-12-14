# Clint · December 13 shadow crash on EVE

## Verified

**Face 608 was legal. Its number became an address.** At 00528DC2 the clip reads the word beside a pointer slot. At 00528DCA it follows that word. [Saved EDI](DECEMBER_CAUSE.md) at 001AF794 equals 00000260. Offset 00001C80 at 001AF840 independently gives 608 × 12 bytes among 628 faces.

**PowerShell on EVE**, using this revision. Read-only. Keep results private.

```powershell
Set-Location -LiteralPath 'H:\PP-lanes\stability' -ErrorAction Stop
python -B incident.py --lab "H:\Primal Prey Recomp\Lab"
python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"
```

Stop on errors. Require a December census match before interpreting empty lists.

## Results

### Verified

Both commands exited 0 on EVE at `b942209` with Capstone 5.0.7 and pefile 2024.8.26. Dump and image checks passed. The archive matched the December census. No game launch.

The per-user install retained those package versions on each repeat. Both commands exited 0 each time on the same incident. All 113 archive members had complete predictions.

| Revision | Incident reader | Archive reader |
| --- | --- | --- |
| `762264c` | Both 007F controls and receiver XYZ matched. Zero dimension matches in 5,617,339 aligned words. | One conditional two-visit candidate starting at 592. |
| `460a54b` | 26 predicted final X words, zero corner matches, 78 conditional source positions and a minimum four-point X span of 0.91650390625. The point allocation remains absent. | None of the candidate child's 16 earlier faces references point 371. |
| `baf3768` | Saved EDI and the fault address agree on 608. The incident edge reaches upper X at all three sizes. Zero of 20,806 ordinary pairs do. | 75 possible owners before the two-visit filter. One conditional pair survives rejected 607 and distinct final root IDs, with predicted indices 357–359. |
| `6f8f11f` | All 256 code bytes matched. Saved EDI 608 agrees with offset 0x1C80. The nearest surviving X and Y scales differ by 9,349,120. No aligned dimension hits in 1,556 ranges. | December census matched. One conditional pair starts the child at 592. Zero candidates start it at 608. |
| `96d836c` | The second endpoint slot at 001AF790 precedes saved EDI 608 at 001AF794. Both prior counters are zero. The conditional X and Y scale sets still have no common value. | 45 of 113 totals changed under modeled preparation. No PreShell additions. The frame check retained the single conditional two-visit pair. |
| `344d3d1`, repeated at `cea172c` | EDI 608 matched the fault address. Root 4, slot 4, six candidate records. The stable scan permits only ID 5 if no lower surface was retained. Thresholds were 0 and 100 ms. | Census matched all 113 members. Of 75 possible owners, one pair survives the two-visit and rejected-607 checks. No pair starts the child at 608. |
| `a74d8b9` | All 256 code bytes matched. The vertex and triangle allocations and the source pointer at 0F6C73AC are absent. Saved EDI 608 still agrees with the face offset. | All 113 predictions completed. The one conditional two-visit pair survives the frame check. None of the earlier child faces uses the final point. |
| `4ae953b` | Saved EDI 608 matched the fault address and offset 0x1C80. The published parser matched the hunt local. Both stack control words were 007F. No X or Y dimension hits in 5,617,339 aligned words. | 113 members, zero incomplete predictions and zero invalid indices. The rejected-607 filter retained one two-visit pair with child start 592 and predicted IDs 357–359. |
| `94945ef` | Saved EDI and 0x1C80 agree on 608. None of 26 predicted final X words matched a corner. The 78 conditional X positions still require a four-point span of at least 0.91650390625. | All 113 members matched the census with zero invalid indices. One pair passed the rejected-607 filter. Zero earlier child faces used the final point. |
| `107ef7c` | EDI 608 equals the read address. Both x87 copies were 007F. Neither dimension search matched any of 5,617,339 aligned words in 1,556 captured ranges. | 113 verified models, 28,162 faces, zero out-of-range index words. One conditional two-visit pair survived rejection of 607. No candidate child started at 608. |
| `204a34f` | Saved EDI 608 matches the read address and offset 0x1C80. The 26 conditional X scales and 108 positive Y scales have zero in common. No aligned dimension hit in the captured ranges. | 113 members, zero incomplete predictions and zero invalid index words. One conditional pair survives rejection of 607, with distinct final root IDs. No earlier child face references the last point. |
| `46067c7` | The 608 read, root ordinal 4, surface slot 4 and six candidate records agree with the earlier replay. The published parser matches the hunt local. Both x87 copies show 007F. | All 113 models and 28,162 faces match the census. Zero out-of-range index words. One pair passes the conditional two-visit filter and none starts the child at 608. |
| `9aced5b` | Saved EDI and offset 0x1C80 agree on 608. Both stack copies show x87 007F. No dimension hit among 5,617,339 aligned words. | 113 manifest matches, 28,162 faces and no invalid source indices. All 84,486 modeled corners fit the prepass flags. Largest group 4,608 corners before tuple reuse. No generated faces predicted. |
| `8004a0d` | Saved EDI 608 equals the fault address. All four positive nonroot candidates lack captured dimensions. None of the 26 predicted final X words matches a corner. | 113 verified members, 28,162 faces and zero invalid index words. The finite UV replay produced 25,744 tuples across 413 groups. No group filled the scratch allocation. One conditional pair survives rejected 607. |

- **Incident.** The saved ordinal at 001AF794 and the loop byte offset agree on 608. All 256 code bytes match. The lower clip replay matched three scratch pairs after 32 midpoints. The texture renderer is CTex2XAARen. The parser rectangles are 1152 × 864 and the separate target is 64 × 64. Both display flags were clear at capture.
- **Earlier face.** 001AF7A4 and 001AF7EC are both **zero**. Use the rejected-607 branch. The +4020 spill is 128 decimal. Both pairs of upper scratch words are zero. 001AF7D0 is nonzero, excluding the proposed polygon overwrite of 001AF7D4. The last row test requires an earlier accepted row above 75 under its stated conditions.
- **Projection.** All 12 captured method pointers match the SSE setup. The old matrix locals were inconsistent. The conditional active-box calculation retained one translation (−41.4652863) after the receiver check and 26 of 75 rounded scales after the binary32 box test. The primary exception stream lacks usable x87 controls. The conversion import cell is absent.
- **EVE follow-up.** A [matching exception copy on the thread stack](EVE_CONTEXT.md) preserves x87 control 007F twice. Independently checked XMM1–6 against all three receiver outputs. The matching local x86 runtime stores a 64-bit integer and returns the low dword in EAX. The replay tests each upper copy independently across 127 limits.
- **Queue.** The candidate root is 4 of IDs 0–5, slot 4, class 0, size 64. The child-list position is zero. No X or Y dimension words survived for the four eligible positive nonroot IDs.
- **Surface history.** The [retention check](EVE_QUEUE.md) read refresh thresholds of 0 ms for type 0 and 100 ms for type 1. Under stable status marking, IDs 1–3 require at least one previously occupied lower surface. ID 5 also fits with none. Prior statuses and ages are missing.
- **Allocation.** Both AF04 requests use MFC42 ordinal 823. The [matching x86 allocator](EVE_CONTEXT.md#does-allocation-clear-the-queue) with the fault-time selector passes flags zero to HeapAlloc. Initial contents are unknown.
- **Queue lifetime.** The [optional `--queue` check](EVE_LIFETIME.md) found no bytes of the 44,804-byte allocation. The saved status pointer predicts root +0C of 0E8C4718 for types 0 and 1. A previously sized root slot retains equal dimensions across the reviewed reset, append, child marking and post-draw stores. An unequal pair requires a different history.
- **Receiver writes.** The [vector check](EVE_VECTOR.md) predicts two entries in five slots, using 64 of 160 bytes. The entire predicted buffer misses the queue. Six modeled spans are disjoint and absent from the dump. The prepass flag values 0 and 1 cannot directly supply either fitted dimension. The location of the 144-byte surface output remains unknown.
- **Prepared IDs.** All 84,486 modeled corner IDs fit the corresponding vertex flag arrays. The largest group has 4,608 corners before tuple reuse. No generated faces occurred in this archive prediction. Runtime tuples remain unknown.
- **Why 608 comes first.** In the [fitted replay](EVE_TUPLES.md), point 18 alone crosses the signed X boundary. Face 608 is its first use. Fitted X with ordinary Y still selects edge two at 00528DCA. Fitted Y with ordinary X reaches no upper X edge. Substituting tuple indices for local IDs matches zero of the three saved pairs. These tests do not establish the live dimension words.
- **Final vertex.** [Three empty-tag x87 payloads](EVE_LAST_VERTEX.md) agree across layouts. Two differ by the independently recovered X translation. Under the same-emitter assumptions, the 26 predicted final X words are distinct and none matches a corner of face 608. The optional `--last-point` check with `--heap` tests four more bytes only after all three corner comparisons match.
- **Selection.** The [optional --selection check](EVE_SELECTION.md) found a numerical example reproducing all six components and the preceding 16 child rejections with one transform. The identical positions projected at 64 × 64 gave components 53–84. Three X scales survive the conditional affine box check. No dimension was read from the child.
- **Source stream.** [Five matrix products](EVE_STREAM.md) match all saved output bytes. The fitted replay also reproduces the six values with the image's SSE operation order. The incoming matrix, scratch owner and actual dimensions remain unknown.
- **Attachment.** The [extended selection check](EVE_ATTACHMENT.md) found one exact 12-byte local translation match among 3,376 modeled frame records. It is the predicted child. The other two scratch vectors jointly match a different record. The face-based attachment remains plausible under the stated ownership and scale assumptions.
- **Registration.** The [identity control](EVE_REGISTRATION.md) placed 0 of 27 marked child positions inside the saved box with the captured local matrix. An earlier top-level submission with that same uncached local transform and an identity input fails this test. A different earlier transform remains possible.
- **Parent fit.** Both [script-scale examples](EVE_STREAM.md#discrete-scale-and-parent-box) match the child points. Neither also matches the saved X and Y widths with any stored parent frame at factor 16. The broader [positive orientation test](EVE_PARENT.md) admits 93 combinations through the widths and X placement, then none through Z placement. The optional `--parent-fit` does not test blends.
- **Pose.** The [table-based replay](EVE_POSE.md) with `--pose` matches all six saved box endpoints, the older polygon at 591, the sixteen X rejections before 608 and all six signed corner components. The same child at 64 × 64 projects to 53–84. Neither live dimension was captured. The earlier [continuous fit](EVE_BLEND.md) missed the box.
- **Archive.** All 113 manifest-matched members parsed with zero incomplete predictions and zero invalid index words. Merging changed 45 totals. No predicted PreShell additions. The whole-group search retained 75 possible owners. The two-visit, rejected-607 and distinct-final-root-ID filters retained one candidate.

### Not verified

The dump lacks the live face record, point array, projection matrix and child dimensions. The model names and vertex IDs below are predictions. The output does not establish a focus event, runtime overflow behavior or a fix.

### Assumptions

With the recovered precision and projection terms held fixed, 26 signed X and 108 positive Y rounded scales survive separate checks. None are equal. This excludes identical child dimensions under the model. [No aligned signed word](EVE_CONTEXT.md#does-any-captured-word-fit-a-dimension) in the captured ranges fits either set. The live child words remain unknown.

With uninterrupted calls and intact saves, face 607 was fully rejected in X. The published nonempty polygon, if from this draw, is from 606 or earlier. The active-box test separates it from face 608 under both modeled precisions. With a current nested return, stable traversal and an ordinary root, exactly two visits fit. After modeled merging the only surviving pair is `gastonia.SSM` (341 points, 594 faces of capacity) and `dart.SSM` (31, 38). The child starts at **592**, so 608 is group 1, zero-based face 16, with predicted IDs **357, 358, 359**. No two-visit candidate starts at 608. Do not apply the reconstructed-607 filter or pass predicted IDs as observations.

## Not verified

**Did stale child dimensions produce extreme points in valid slots?** Low confidence. Use dump 160164. Addresses and dwords are hex, counts decimal.

| Check | Decision |
| --- | --- |
| Origin 001AF9B0, extrema 001AF9A0 and 001AF988, reciprocal 001AF9C8 | `No common X dimension` excludes the [24-bit model](PROJECTION_STACK.md#recover-x-without-the-view-matrix) under the printed assumptions. Check the extra origin assumption for the active-box fallback. |
| Queue extent 001AFB94 and each eligible child's signed Y/X at +228/+22C | Zero fits **and** zero unresolved exclude that scale model. Ordinary dimensions at emission defeat this cause. |
| 001AF7D4 = 005126C9 | Nonzero 001AF7D0 [rules out polygon overwrite](DECEMBER_CAUSE.md#can-a-polygon-imitate-the-conversion-return). The return could still be stale. |
| Current return plus either 001AF7D8 = 0 with matching saves or [growth evidence](CHILD_PROJECTION.md#can-the-root-have-requested-more-than-one-child) such as 001AFBA4 = 0 | Look for `exactly two visits` without conflict. An empty two-visit list challenges the traversal or archive assumptions. |
| 001AF7A4 and 001AF7EC both 3 | Use reconstructed 607 if the reader recovers (26,74), (25,74), (34,75) with X limit above 34. Different scales with two visits require the child to start at 608. |
| Both zero | With two visits and an ordinary root use [rejected 607](MODEL_REMAP.md#what-if-607-was-rejected-in-x). Use the narrower count only if this draw produced the older polygon and it needs a different scale. |

**Only for an existing second dump of this exact exception**, append `--heap "actual-file.dmp"` to the incident command. The original lacks these bytes.

1. Require four dwords at 115A134C equal to 0EC59348, 372 decimal, 0EB75020, 628 decimal. Stop on mismatch.
2. Any signed ID j outside 0–371 falsifies the all-valid hypothesis. For valid j compare 0EC59348 + 8 × j with the stack pair.

| Corner | ID address | Stack | Expected X / Y |
| --- | --- | --- | --- |
| 3 first | 0EB76CA8 | 001AF828 | 80222100 / 4224AB00 |
| 1 | 0EB76CA0 | 001AF818 | 7F9D3600 / 41830A80 |
| 2 | 0EB76CA4 | 001AF820 | 7F36A300 / 4074B700 |

One match excludes purely out-of-array reads. Three distinct matches confirm extreme points in the array. Pass verified decimal IDs to the archive command as `--indices A B C` in **1, 2, 3** order.

## Assumptions

Assume intact saves and stable storage. Confirmation needs the emitting child's dimensions and a conversion retaining the low 32 bits on overflow. Missing bytes are inconclusive.

**Source proposal only.** Validate all three signed IDs before gathering. Before horizontal clipping, report and skip triangles with every Y below zero or every Y above the verified inclusive limit. Keep equality. The smallest recorded Y is 1,081,390,848. Read Y through the updated point pointer at **both** upper copies. A first-only correction [predicts another read through 608 at 00528DDF](CLIP_REPLAY.md). No patch applied.
