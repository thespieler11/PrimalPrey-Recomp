# Why the December shadow clip reads address 608

## Verified

**The address is predictable from the triangle counter.** The [pinned image](CLIP_IMAGE.md) has a pointer-level error in both upper horizontal Y copies. The [reported incident](../../TRIAGE.md) stopped at the first. No damage to the saved counter is needed. All addresses and offsets here are x86 hex. Counts are decimal.

The [EVE follow-up](EVE_CONTEXT.md) independently varies the two Y reads over limits 1 through 127. Correcting only the first predicts a wrong Y on edge two followed by another ordinal read at 00528DDF on edge three. The same report checks the stack copy of the floating-point state and tests which dimensions could have led to this branch.

Write M(a) for a four-byte load. A slot s contains the address of an (X,Y) pair. The lower horizontal and upper vertical copies use M(M(s) + 4) for Y. The upper horizontal copies use **M(M(s + 4))**. Ghidra headless decoded 145 instructions in the horizontal helper. In its raw P-code the addition at 00528DC2 consumes EBP, then a LOAD feeds EDX. The LOAD at 00528DCA uses EDX directly. The second chain starts with ECX at 00528DDC and ends at 00528DDF. [Reproduction commands](CLIP_IMAGE.md#assumptions) use the decoder with `-noanalysis` and explicitly request instruction P-code.

| December edge two | Recorded or derived value |
| --- | --- |
| Low slot s before EBP changes at 00528DC5 | 001AF790, after lower clipping M(s) = 00792D68 |
| Y address under the lower copy convention | 00792D6C, containing C1A00E99 |
| Neighbor s + 4 | 001AF794, also fill frame 001AF7FC − 68, saved EDI |
| Saved EDI | 00000260, independently 001AF840's value 1C80 divided by 12 decimal |
| Fault | EIP 00528DCA, EDX and read address both 00000260 |

The two outer direct returns identify the [2× gather](SHADOW_QUEUE.md#why-another-shadow-quality-can-change-the-fault-address). The base and 4× gathers use the same helper with different saved values.

The loop has **628 submitted faces**. Face 608 is legal. The first edge has both X values above an ordinary limit. The second crosses it in decreasing order, placing the low slot on the right. With increasing order it is the other copy at 00528DDF that would use the saved ordinal, assuming the first succeeds. The same defect can therefore give two fault PCs. [Edge order](CLIP_REPLAY.md#edge-order-rules-out-equality-without-relying-on-the-setter) and [producer evidence](VERTEX_PRODUCER.md) explain why an ordinary 64 × 64 point set should miss this code.

## Not verified

No local incident dump, live data, reproduction, source expression or fix. The native executable missing from the installed Ghidra 12.2 tree is `Ghidra/Features/Decompiler/os/mac_arm_64/decompile`. Only Linux and Windows x86-64 native directories were present. The Java P-code check ran without it. No installer or change to the shared toolchain is needed for that check.

## Assumptions

### Confidence and falsifiers

- **Immediate cause, very high confidence.** On this caller layout the upper X path reads a neighboring slot when copying Y. A matching unmodified decreasing second-edge frame with the same instruction bytes but M(ESP+40) unequal to EDX, or an offset at the loop frame minus four unequal to 12 × saved EDI, would invalidate the ordinal reconstruction. A different frame or a fault on the other copy needs separate analysis. The disassembly cannot distinguish an original source typo from a code generation error.
- **H1, leading upstream hypothesis, low confidence.** A recursively emitted record uses stale or never assigned dimensions. It projects extreme pairs into valid point slots. The [root writes both sizes, each child reads its own](CHILD_PROJECTION.md), nested conversion residue survives, and all six integers are exact multiples of 128. The three X words cluster around the signed boundary if viewed as unsigned. This fits a common large scale and narrowing, though it requires **two** extreme dimensions and a compatible conversion. The [required X spills](PROJECTION_PRECISION.md#one-conversion-test-can-exclude-both-x-dimension-signs) exclude signed saturation or an 80000000 overflow result for either scale sign. An invalid index defeats the clean in-range version. Ordinary dimensions at production for the actual emitting record with normal scale and conversion defeat this specific scale explanation.
- **H2, alternative, low confidence.** The gather addresses data outside an ordinary array through wrong indices or a changed binding. The gather never checks the point count. I found [no ordinary rebind](DISPLAY_RECOVERY.md#can-the-gather-switch-arrays-during-the-face-loop) inside the loop. All three reads use one point base. With the expected base and unchanged copies, this needs [three distinct out-of-range addresses](VERTEX_PRODUCER.md#mac-follow-up-on-the-three-gather-addresses). Even one valid matching extreme pair at the expected binding excludes a purely out-of-array explanation. The [loader paths reviewed](MODEL_REMAP.md) preserve valid local indices under stable inputs, even when the counts change. In-range matching data could also have been overwritten after projection.

### What can the original minidump still answer?

Run `python -B incident.py --lab "H:\Primal Prey Recomp\Lab"` locally on EVE against the pinned evidence. This check uses only the existing stack. **All counters below are predictions to test.** Capstone and Ghidra agreed on 1,262 instruction starts in 16 blocks, including the polygon builder, horizontal and vertical helpers, gather, bindings and setters. The Java script prints the P-code for the key stores.

- **001AF83C** is loop frame −8. At 005299A6/B5 the second clear setup spills receiver +4020 here. No later explicit frame store in the loop touches those bytes before the fault. At 00529FAF/BC the height setter writes twice the input to +4020 and one less to +4028. A spill of 128 decimal thus predicts Y limit 127, and X limit 127 if the standard square setters ran unchanged. This is a check independent of the surface descriptor. It cannot recover the emitting child's dimensions.
- **001AF754 / 001AF758** are the polygon builder's EDI / ESI saved at entry to edge two. Zero and 001AF7A8 would confirm zero points appended on edge one. Edge two has yet to return. The reader checks the other saves and fill receiver too. In particular, the saved EBX at 001AF760 should hold the address of point three (001AF828).
- **001AF7A4 / 001AF7EC** are fill frame −58 and −10. At 00528FC8 the builder returns its output count. At 00529473 the fill stores it and then iterates the scan cursor up to that count. The current call has reached neither store. Each pass through 00529A09–77 reuses the same stack depth. If intact these two words should still agree on **face 607**.

| Both counters | Interpretation assuming consecutive calls, no earlier upper copy and no intervening buffer writes |
| --- | --- |
| 0 | All three edges rejected. The triangle was wholly below zero or wholly above the X limit. For the ordinary square projection contract, at least one problem predates face 608. The closing copy with zero emitted points copies the first pair onto itself, leaving older scratch. |
| 3 with published scratch and intact closure | The three emitted X values are positive. A lower clip would emit a zero X, including on equality. Each inside edge appends its second endpoint, so the polygon order is B,C,A,B. The corresponding inputs in gather order are **(26,74), (25,74), (34,75)**. All are plausible for 64 × 64. No unchanged gathered address can be shared with 608. This would locate a sharp change between consecutive faces, without proving an object boundary. |
| Missing, inconsistent or other | Leave the published scratch unattributed. Recheck the saved cursor, earlier clipping, memory reuse and caller. |

**Check 001AF7D8 even if the queue extent is missing.** A zero with current producer saves and the reported conversion return restricts this root to [one direct leaf and no grandchildren](MODEL_REMAP.md#a-four-byte-test-for-exactly-two-visits). Compare the two-visit subset from the archive command. The historical raw header totals alone give no two-model fit.

The [queue extent check](CHILD_PROJECTION.md#can-the-original-stack-bound-every-possible-child) uses 001AFB94, 001AFB8C and 001AFB90 to constrain the child set and tests any surviving dimension words. The [stack matrix check](PROJECTION_STACK.md) in the same command can also test H1 if former operands survive. It excludes the overwritten matrix and checks the earlier operands against the active box copies. Only if those checks pass, compare the inferred translations against the six extreme values and, separately, the candidate preceding face.

### What if both counters are zero?

**The published scratch admits only 0 or 3 for face 607** under intact consecutive calls with no earlier upper copies. No counter value was available on the Mac. The pairs starting at 001AF7A8 have X values 25, 34, 26, 25. Every accepted lower clip appends a zero X. A nonempty output shorter than three would close by repeating the first X in the second or third slot. Four or five outputs would require a lower clip and include a zero within the first four slots. With three outputs, only an unclipped triangle can match. The three possible nonempty counts are 3, 4 and 5. The [test](test_clip_stack.py) checks the signed boundary classes, including ties.

Zero still tells us something. The builder at 00528FBD–CA copies the first pair **onto itself**. At 0052948E the scan skips all edges. A previous fill exited with minimum row greater than maximum row (005294DD–EF and 00529572–87), or the initial sentinels still hold. The test at 005294B0–B6 therefore skips the row loop too. Any number of consecutive empty calls preserves **both** the earlier polygon and the [last row locals](#four-surviving-words-from-the-last-row). If this submission emitted even one nonempty X polygon, the published triangle is the **last such polygon at or before 606**. It could instead predate this draw if all earlier faces were rejected. A normally projected root with even one submitted face guarantees a nonempty polygon.

On a verified 128-row square target the reader checks the same endpoints and [translation exclusion](PROJECTION_PRECISION.md#a-much-tighter-check-if-face-607-is-confirmed) in the zero case. A contradictory row suppresses the comparison. Missing rows cannot confirm the attribution. With an ordinary root and just one child, a rejected 607 places the start of the child **before 608**. If the earlier polygon and 608 also require different scales, the polygon has to be the last emitted root face. Every earlier child face then had to be rejected in X. This conclusion requires unchanged valid local indices, fixed scale within each visit and at least one emitted root face.

### Can a polygon imitate the conversion return?

**A nonzero dword at 001AF7D0 excludes this particular overwrite.** With no upper copies, only a five-point output reaches the [conversion return](MODEL_REMAP.md#a-four-byte-test-for-exactly-two-visits) at 001AF7D4. Five requires three accepted edges, two strictly increasing lower clips and one decreasing edge. In cyclic order their inputs must be negative, zero, positive. The middle value is nonnegative to accept the first edge and nonpositive to clip the second. Each of these three edges begins its output with X zero, including the first edge whichever rotation was used. The closing stores at 00528FC3/CA must therefore write zero at 001AF7D0 before writing the first Y at 001AF7D4. Shorter outputs cannot touch either dword. A zero is inconclusive. A nonzero value still permits an old call or another writer. The check requires intact stack storage and the same no-upper premise.

### Could an earlier shadow fill have painted the bad pairs?

**A direct overwrite by the earlier byte fills alone cannot explain even one pair in ordinary point storage.** At 00529A53/59 every face receives the same argument from loop frame +8 (001AF84C). At 00529555/61 the fill loads its low byte and repeats it. Each ordinary 0–125 coordinate starts with three zero high bytes. Even allowing arbitrary coverage and overlap, the only possible high bytes are zero and that one color. X₃ alone requires three different nonzero bytes, 21, 22 and 80 hex. I checked all 256 colors at all four byte alignments for each published pair. None fits. This argument assumes a stable argument and ordinary initial points. It does not exclude an indirect change to an index, pointer or other state.

There is also a geometric bound on the reviewed 2× path, **even if earlier vertices were extreme**. Assume intact square setters, storage and calls, and [no earlier upper X copy](CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces).

- The constructor requests 4020 hex bytes at 00528AF2–00528B05 and rounds the usable pointer up to an eight-byte boundary. This leaves at least 4000 hex bytes, enough for 128 × 128. The active point and face allocations are separate under ordinary allocator behavior.
- At width W, edges accepted in X finish with 0 ≤ X < W−1. Negative endpoints are replaced by a zero crossing. Any extreme Y from lower clipping is still subject to the vertical rejection and clipping step. For returned vertical clips, X midpoints stay between their inputs and cannot overflow at these widths. Accepted rows are within 0..H−1. The scan at 0052923B–FD walks between endpoints, visiting both, without storing the step past the last one.
- The fill stores bytes from the left endpoint up to **but excluding** the right. It resets the two row entries to signed maximum and minimum at 00529533/47. On an untouched row, the subtraction at 00529558 wraps to one, but the signed JLE at 0052955E takes overflow into account and skips the write. The span therefore stays within its row. This excludes the ordinary fill path as a writer into either live allocation. It cannot establish the allocator, pointers or limits from the stack.

### Four surviving words from the last row

The [reader](../../incident.py) checks the last nonempty polygon. It requires the earlier saves, both counters equal to three or both zero, the published polygon with closure and a 128-row spill. This check uses the **original stack**, with no new heap reads.

| December address | Meaning after the last row iteration | Last store |
| --- | --- | --- |
| 001AF7E8 | Next row address N | 00529584 |
| 001AF7F0 | Row address plus left endpoint S, even when no bytes were written | 0052950E |
| 001AF7F4 | Right endpoint R | 00529524 |
| 001AF7F8 | Left endpoint L | 00529505 |

The current fill has only reached 0052946E. The polygon starts at 001AF7A8 and edge one appended nothing. The inferred row address **S − L** must be eight-byte aligned. The independent width **N − S + L** modulo 2³² should be 128. Never follow these words as pointers.

There are two possible results under standard 128 × 128 state. At 00529949/55 the gather initializes the row range **once before the face loop**. The scan increases the maximum at +4008, while the fill advances only +4004 past it. The maximum can therefore belong to an earlier triangle.

1. **L = 30 and R = 34 decimal.** For (25,74) → (34,75) the first step on row 75 is at X 30. The return to (26,74) visits X 34 through 31 on row 75, stepping off on the tie at 30. The horizontal edge stays on row 74. If no earlier accepted row exceeded 75, the last span wrote X 30–33.
2. **L = 7FFFFFFF and R = 80000000 hex.** An earlier face must have reached a higher row. The current polygon leaves that row untouched. The signed skip above explains why these two extreme values are legitimate here.

Other endpoint pairs, a misaligned row or inconsistent width invalidate this joint reconstruction. The reader withholds the two-face scale comparison on a contradiction. Missing words leave the original counter test alone. Neither outcome proves that 607 and 608 belonged to different records. The Mac has no values for the four locals.

### Did an earlier upper clip finish?

**Two surviving X words can rule out any earlier completed positive-limit upper X clip** under the assumptions below. This uses the archived dump, even without a heap. It tests the premise behind the [earlier-face connectivity check](CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces). It cannot assign activity to a particular draw or distinguish H1 and H2 by itself.

The [image checker](clip_image.py) places all 12 upper scratch dwords in the unbacked tail of .data, after 0060EFFF and before 0079D3C0. A file-wide search for the twelve aligned word addresses as little-endian literals at **any** file offset found references only in the two helpers. This does not exclude computed aliases. ENGINE reported a captured range spanning these globals. The [incident reader](../../incident.py) checks coverage separately.

| Axis | Initial low, high, midpoint coordinate slots | State when 00528DCA faults |
| --- | --- | --- |
| X | 00792D60, **00792D48**, **00792D90** | 00528DBC has just stored zero to the first. 00528DC5 only loads the high slot address. The high store at 00528DD6 and midpoint setup at 00528DED are still ahead. |
| Y | **00792D54**, **00792D7C**, **00792D84** | The scan at 0052949D has yet to process this polygon. No member of this triple was written by the current horizontal helper. |

In either upper loop let U be the positive signed limit. If the initial high coordinate equals U, the helper takes the equality exit at 00528DF2 or 00529118. The initial high still holds U, and the midpoint may be stale. Otherwise each unsuccessful midpoint replaces one endpoint, with that endpoint's old slot becoming the next destination. At 00528E0D/28 or 00529143/50 the last iteration leaves **three distinct slots** holding L ≤ U, H > U and U = signed32(L + H) shifted right arithmetically once. This invariant depends on the comparisons, even if a sum wrapped. The ascending and descending orders use the same scratch.

- **X** — Overwriting only the initial low slot cannot erase both H and U. On equality the high slot also survives. Check 00792D60 = 0, then read the two bold X dwords as signed a and b. Two zeros exclude an earlier completed upper X clip. A positive value indicates earlier activity. A former 2× limit must occur among a, b or their wrapped midpoint, depending on which role was overwritten. Membership alone is insufficient.
- **Y** — All three zeros exclude an earlier completed upper Y clip. For equality, the second slot is the candidate limit with the first in [0,U]. For bisection, sort the three words. Require a positive middle value below the maximum, equal to the wrapped midpoint of the outer values. Both explanations can fit. For example (0,127,63) allows equality at 127 or a final midpoint at 63.
- A surviving Y outside 0–124 would be inconsistent with **only** ordinary truncated 2× projections at sizes 16, 32 and 64 and ordinary clipping throughout. A child sized 64 on a 32 root can reach 63 without exceeding 124. A 4× pass, another writer or earlier abnormal input can change that interpretation. Even entirely zero scratch permits many earlier fully rejected extreme faces.

This interpretation requires initially zero storage, positive stable limits per call, completed earlier calls, no clearing, reentrancy or unrelated writes. The history spans the lifetime of the globals. A nonzero X result would warrant checking earlier renderer selection and whether any earlier ordinal really was readable before drawing conclusions from the prefix. It need not be from this submission. An independent integer rotation check retained the actual Y limit and a positive surviving X in 128,464 cases across limits 15, 31, 63, 127 and 255 including equality and near-INT_MAX endpoints. All standard 2× cases retained the true X limit among the candidates. No archived scratch values were available on the Mac.

### Smallest read-only decision on EVE

Use only an existing private dump from the same incident with heap coverage, or an already stopped matching exception context. No attachment, capture setting changes or new launch requested. Report.wer alone cannot answer this. The [coverage audit](VERTEX_PRODUCER.md#surviving-values-and-absent-ranges) reports zero bytes for the binding, face and point allocations in the archived 160164 minidump. Do not read these absolute addresses in another process. For a repeat, validate the build, read AV, EIP, second-edge return at ESP+14 = 00528F0D, ECX = ESP+38, ordering word at ESP+18 = 1 and EDX = M(ESP+40). Use that thread's EAX as R, M(ESP+40) as i and M(ESP+A8) as the loop frame. Verify loop frame = ESP+F0 and M(loop frame − 4) = 12 × i.

**Smallest practical first read with a trusted binding, four bytes.** Choose the third corner because its X changes sign. Read signed j at **0EB76CA8–0EB76CAB**. If outside [0,372), stop following that ID. This rejects the all-valid version of H1. If inside, a purely out-of-array explanation for all three pairs fails under stable ordinary storage. Compare one dword at **0EC59348 + 8 × j** with **80222100** at 001AF828. A match puts the negative X inside the point allocation. It still cannot distinguish projection from a later write. A mismatch calls the binding, storage history or timing into question. A changed binding can also make a valid ID misleading, so start with step 2 below whenever binding is in doubt.

**If only fragments survive**, there is an even smaller conditional range test. The third corner source is sign-extended at 005127F8, increased by the point cursor at 00512800 and stored as a dword at +8 at 0051280F. At 00529A44–49 the gather reloads the full dword and scales by eight. With cursor 0–372 and no later change, j lies between −32,768 and 33,139. Its unsigned low word is below 372 exactly when j is in range. The [gather checker](clip_gather.py) verifies all 65,908 possible sums.

| Byte at 0EB76CA9 | Conditional interpretation |
| --- | --- |
| 00 | In range, 0–255 |
| 01 | Inspect 0EB76CA8. Below 74 hex is in range. 74 hex or above is outside. |
| 02–FF | Outside, including negative indices |

No single fixed byte always suffices. For example 0 and 512 have the same low byte, and 256 and 372 have the same second byte. **Never use a partial ID to address point memory.** Post-emission corruption can invalidate this shortcut. These bytes are part of the same face, so they do not increase the complete read budget.

1. **All three indices, 12 bytes** if the December binding is trusted. Read three signed little-endian dwords at **0EB76CA0–0EB76CAB**, face base 0EB75020 + 12 × 608. Compare each with [0,372). One invalid index rejects the all-valid H1. One in-range index challenges H2 with unchanged binding and ordinary storage. A mixed result needs both checks below. The same three IDs can [filter candidate models](MODEL_REMAP.md#how-much-of-the-model-can-contain-face-608) using only the existing local archive.
2. **Verify binding first on a repeat.** Read 16 bytes at R+403C..404B (115A134C–115A135B). In order these are point base P, point count N, face base F, submitted count T. Compare against the saved P at ESP+B8 and the five words at ESP+10C (T, point capacity, face capacity, F, produced points). December predicts 0EC59348, 372, 0EB75020, 628 for the binding. A disagreement moves binding or timing ahead of both simple explanations. Require 0 ≤ i < T before reading F + 12 × i. Never follow a suspect index outside [0,N).
3. **Read just eight bytes per valid index j at P + 8 × j**. Compare in submission order with ESP+C4..DB (001AF818–001AF82F). The expected hex pairs are (7F9D3600,41830A80), (7F36A300,4074B700), (80222100,4224AB00). At most **52 heap bytes** including the binding and face. All valid and matching puts the extreme values in the allocation. All invalid with a matching binding favors H2. Sane memory with extreme copies means recheck intervening changes or the frame. Missing pages are inconclusive.

Only if H1 remains plausible, [two matrix words](PROJECTION_PRECISION.md#two-more-dwords-if-the-point-data-matches) at 0E8B79E0 and 0E8B79E4 can reject the single-emitter 24-bit model before a child walk. Then check the [emitter](CHILD_PROJECTION.md#the-two-inputs-to-the-rasterizer). The root at M(ESP+3B4) was 0E8B78D4. Its Y and X dimensions are at 0E8B7AFC and 0E8B7B00. The clip limits are at R+4024/+4028 (115A1334/115A1338). These do not establish the child sizes. The candidate parser pointer is M(ESP+BC), recorded as 0F680048. For record C, read the signed vertex count at M(M(C+0C)+4)+8A as a 16-bit word. Accumulate vertex ranges in emission order, root before descendants. Use count M(C+70), signed 16-bit IDs at M(C+7C), skip −1. Bound each ID by the queue count at parser+47330 (0F6C7378) and 80. Descend at M(parser+47294) + ID × 0x230 (base cell 0F6C72DC). Stop on missing memory, cycles or inconsistent totals. Only for an owner consistent with all three indices, compare M(C+228) and M(C+22C) with the [inverse bounds](CHILD_PROJECTION.md#how-large-would-the-dimensions-have-to-be). Ownership by point range assumes valid local indices. For face ownership, the [filtered group walk](MODEL_REMAP.md#conditional-follow-up-after-the-52-byte-check) compares the prepared tuple, original face and submitted index for each corner.

### Optional comparison with existing heap evidence

The ordinary `incident.py --lab` command remains sufficient for the archived stack and globals. Only if a second private minidump already exists **from the same December exception**, append `--heap` with that local file's actual path. No new collection is requested. The last argument below stands for an existing file on EVE.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --heap "path-to-same-exception.dmp"
```

The [comparison](clip_heap.py) uses the pinned original as its reference. It requires a matching x86 exception thread, site, read address, 48 register bytes, 256 code bytes, and stack ranges 001AF768–001AF797, 001AF7FC–001AF84B and 001AF860–001AF873. These are identity checks in addition to the heap budget. It will decline a different occurrence, an unrelated heap snapshot or a dump missing any of those anchors. Matching bytes cannot authenticate a file's origin.

The file is opened read-only. The reader uses the MemoryList or Memory64List descriptors to seek directly to the requested bytes. It joins adjacent ranges and rejects conflicting overlap. First it requires the exact 16-byte binding. It then checks corner three first and finishes the other two corners. A valid ID allows the corresponding eight-byte point read. **At most 52 distinct heap bytes** are inspected. Missing heap bytes are reported as unknown. Only IDs and match results are printed from this comparison. Keep the output private. A rejected additional dump sets a nonzero exit after the original report. A completed comparison with missing heap coverage can exit zero.

I checked descriptor order and widths in the installed Ghidra FileFormats classes and exercised both stream layouts with artificial data, including split ranges and conflicts. No second incident dump is known to be available. The command has not been run against the original Lab.

### Mitigation proposal only

**A whole-triangle Y rejection would catch the recorded inputs before any midpoint or upper X read.** The smallest signed input Y is 1,081,390,848. For a checked inclusive Y range [0,V], if all three original Y values exceed V, every convex combination also exceeds V. Likewise for all three strictly below zero. At the proposed source boundary after a validated gather and before the call at 00529A60, report the violated projection contract and omit only a triangle proven wholly outside. Compare signed values directly without subtracting, adding or taking absolute values. Keep equality. A single outside vertex is insufficient. For V = 31, 63 or 127 this test takes the first branch on 608. **V is inferred.** This does not recover the intended geometry or protect other triangles that straddle the Y range.

**Correcting just the faulting lookup would move the same read to the closing edge.** On edge two, even with the first lookup corrected, the other neighbor supplies low X = 0 as high Y. The X bisection still finishes for the three standard limits. The builder resets the two slots for (3,1) at 00528F57–6E. This is an increasing crossing. The high slot is now on the right, so 00528DDC/DF would again follow saved 608. The return would be 00528F73. Correcting just the later lookup leaves the original fault unchanged.

[Counterfactual arithmetic](CLIP_REPLAY.md#where-would-the-triangle-go-with-both-lookups-corrected) predicts that correcting both lookups would ultimately produce no spans for 608 with either midpoint width. The two widths put the polygon on **opposite sides** of the surface. This is a reason to stop impossible input early and investigate the producer separately. No patch was built or applied.

For a future source reconstruction, use the lower helper's point lookup for **both** upper Y reads after the lower slot update. Preserve endpoint ordering, equality and the updated scratch pointer. Separately validate all three indices before gathering and require projected pairs to meet the active surface contract before rasterization. If child scaling is confirmed, pass the root target dimensions explicitly through recursion. Decide how to report and contain an invalid submission with the lead. A bounds check on ordinal 608 passes here. An index check alone misses valid slots containing extreme pairs. Correcting only the reads leaves arithmetic and span safety unresolved. No patch, quality change or disabled shadow pass is proposed for the installed build.
