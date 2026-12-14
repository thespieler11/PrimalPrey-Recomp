# Can model loading explain three out-of-range indices?

## Verified

**The two count-changing paths examined preserve valid local indices under the conditions below. They can change which models fit the observed capacities.** The earlier [header search](VERTEX_PRODUCER.md#offline-model-and-count-cross-check) cannot exclude a model on size alone. This finding concerns the [second upstream hypothesis](DECEMBER_CAUSE.md#confidence-and-falsifiers).

Capstone and Ghidra agreed on 1,400 additional instruction starts in eleven blocks of the [pinned EXE](CLIP_IMAGE.md). Addresses and offsets are hex. File offsets and array counts given as decimal are labeled. The following names describe observed operations.

### Archive to face lists

1. At 004F2C17 the constructor 00519010 installs table 005C52BC at 005190B7. At 004F2C39 the caller invokes 0051B760. Its non-.FMF path calls slot +8 at 0051B889, matching 005195A0. At 005195CF the load arm goes to 0051A402. It requests four bytes, terminates them and compares five bytes with the SSMO string at 005FFB60.
2. Nine 16-bit fields follow. In file order the destination offsets are +80, +82, +8A, +8C, +8E, +84, +88, +86 and +90. Thus vertex and face counts occupy **decimal bytes 8 and 10**. For +82 = 0, 0051A605 subtracts 22 decimal and the next read supplies the body. For +82 = 1, two sizes precede the data. Equal sizes use a copy. Unequal sizes call 005949E0, whose initialization uses the 1.1.3 string at 0060C454. The image also contains an inflate 1.1.3 credit. The offline parser tries a bounded zlib stream on that branch.
3. At 0051A6E9–0051A743 the loader takes 36 decimal bytes per face from the start of that body into model +7C. At 0051B0DC–0051B150 it counts faces matching the current group by signed word at face +20 and builds the group's list of 16-bit face ordinals in ascending file order. The list and count go to group +18 and +0E. Group pointers go into the array at model +8. The [emitter](VERTEX_PRODUCER.md#call-path-and-producer) uses precisely this layout at 00512781–0051281B. It selects groups, then looks up each listed face before adding the vertex cursor to its three signed words. Submitted ordinal 608 need not be file ordinal 608.

### Changes after load

Following the success branch at 004F2C40, the same receiver passes through 0051DE40, 0051DF00, 0051D160 and 0051C120 in that order. The first receives axes 1,2,0 and factors −1,+1,+1. This preserves equality of ordinary finite triples.

| Stage | Evidence | Index consequence |
| --- | --- | --- |
| Vertex merge | Constructor 00519153 clears +94. At 0051DF3F–77 nonzero +94 selects an identity map. On the zero arm, 0051DFB5–0051E082 compares XYZ with earlier vertices over every frame, using the x87 C3 bit. A full match at 0051E11C copies the earlier map entry. Otherwise 0051E05B assigns the next ordinal. | By induction every mapped ID lies in [0,K) for K distinct trajectories. The first ID is zero. Reuse can only copy a previously assigned ID. |
| Rewrite | 0051E095–D7 replaces the first three signed words of each 36-byte face through the map. 0051E162–D9 copies positions by mapped ID. 0051E4B6/BB publishes K at +8A. | Comparing header vertex counts directly against the final 372 can miss a fit. The face count does not change here. |
| PreShell | 0051D18D–F0 requires a case-insensitive PreShell key (005FFB7C, MSVCRT _stricmp) and group flag 400 hex. 0051D23A–0051D35E marks selected face ordinals once and appends copies. 0051D3C5–0051D478 marks and numbers their distinct referenced vertices. | For D distinct selected vertices the extra map has values [0,D). Every copied corner was included when assigning those IDs. |
| Append | 0051D488–0051D522 adds K to each copied vertex ID and exchanges the first two corners. 0051D8CA caps batches at 500 decimal. 0051D9E5 writes the copied face ordinals into the new list. 0051DDF4–0051DE05 adds selected face and vertex counts to +8C and +8A. | Extra IDs lie in [K,K+D). The original IDs stay below K. Both capacities can grow. |

The implication for an intact submission is stronger than a count match. If the producing record starts at cursor B and has V points after these operations, every valid emitted index is in [B,B+V). With consistent nonnegative traversal totals, B+V ≤ 372. Thus **even one index outside [0,372) would require another explanation** such as a bad source or group lookup, a different conversion path, changing counts, a later write or a changed binding. The same argument cannot rule out a wrong but in-range ID.

### A second representation of the corner IDs survives model preparation

**A matching heap can distinguish a wrong original face lookup from a later change to the submitted indices.** The group stores a second route to each vertex ID. This goes further than re-reading the same three dwords through another base.

After the count changes, 004F2CD5 calls 0051C120. In its tail, 0051CE88–0051CFAB creates a group-local list of unique vertex IDs at group +14, with count +0C. That list loses the original corner order. A separate loop at 0051CFE4–0051D126 builds the following ordered representation from the face list.

- 0051D028–0051D05A reads the group's face ordinal and fetches the corner's signed ID and two floats from the 36-byte face. It iterates corners 0,1,2. The source offsets are 2 × corner for the ID, 8 + 8 × corner and 12 + 8 × corner for the floats, in decimal bytes.
- 0051D062–0051D0B3 and the match arm 0051D141–50 reuse or append an (ID, float, float) tuple. Both arms write a **16-bit tuple index** into the group +20 array. At 0051D0FA–11A the tuple array is copied to group +1C with count at +10. The same ID can occur in several tuples.
- The shadow prepass at 00512C19–77 tests group eligibility, walks the +1C tuples and marks the first dword of each as a vertex ID. Later 00512781–0051281B instead reads +18 and the original faces. This permits a consistency check. The two lists have a common source at preparation time.

### Conditional follow-up after the 52-byte check

Only if a matching heap exists and finer attribution is necessary, use the [record walk](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve) with one additional cursor for emitted faces. All additions below use byte offsets, with structure fields in hex and multipliers in decimal. M is a little-endian dword and S a signed 16-bit word. Stop at missing pointers, overflow or inconsistent counts.

1. For each visited record C, let H = M(C+0C), O = M(H+4), V = S(O+8A) and B the point cursor before this record. Enumerate g in [0,M(H+28)) in ascending order. Require the group array count at O+0C to cover g. Let A = M(M(H+24) + 4g) and G = M(M(O+08) + 4g).
2. At 005126FD–0051275C, selection requires bit 2 hex set and bit 800 hex clear in M(A), the byte at M(M(H+68)+18)+g nonzero, S(G+0E) positive and signed M(A+0C) nonnegative. The routine clears then conditionally sets bit 4000 hex in M(A). Emission uses that final bit. Compare the predicate with the bit. Shared or mutated state can invalidate reconstruction. Sum selected S(G+0E) values, then descend after advancing B by V. Check totals against 628 and 372. A match alone does not prove historical selection.
3. At the group containing submitted ordinal 608 let q be 608 minus the total previously emitted. Read f = S(M(G+18)+2q). Require 0 ≤ f < S(O+8C). For each corner k, compare three IDs.

| Copy | Address or expression |
| --- | --- |
| Prepared group | t = S(M(G+20) + 2 × (3q+k)). Require 0 ≤ t < S(G+10). Read signed M(M(G+1C) + 12t). |
| Face source at emission | S(M(O+7C) + 36f + 2k) |
| Submitted, rebased to local | Signed M(F + 12 × 608 + 4k) minus B. F is the checked live face base. |

All should agree in [0,V). A face/tuple discrepancy puts group selection, indexing or changes since preparation in question. Agreement there with different submitted IDs points to the cursor, emission or subsequent changes. Agreement across all three with matching extreme pairs favors a point-side problem. The actual emitter now has a concrete C for the dimension check. An out-of-range tuple ID present at prepass time would already violate the earlier mark-array contract. The prepass skips ID zero, so that last inference requires a record visited by both traversals.

### How much of the model can contain face 608?

**Only the last 24 faces of a record in unfiltered group order can contain 608.** The count loop adds the whole signed face count at 00512509–14. Emission tests each group's bit at 00512787, walks every selected list to its count at 00512817 and adds the number sent at 00512849–55 before descending at 005128AB. These visits therefore contribute contiguous blocks. The incident has 20 submitted faces left including 608, and only four omitted across all visits. If at least 24 faces followed the candidate in its own record, even dropping four would leave 20 after it. Only 19 were submitted after it. The bound assumes consistent visits and a partition of the prepared faces into groups.

**A boundary immediately before 608 is more restrictive.** If the [two-face scale comparison](PROJECTION_STACK.md#use-on-the-existing-incident-only) requires a new emitter and the assumption of valid stable local indices holds, the entire owner has at most 24 prepared faces. The first submitted face must be first in a selected group. All skipped groups before it together account for at most four faces. An owner with 20 submitted faces takes the whole remaining submission. Smaller owners allow later visits. Either way a child with 25 or more prepared faces cannot *start* at 608.

The [archive audit](model_counts.py) now tests those conditions even without indices. It retains the historical one-to-four size comparisons separately. The [owner search](clip_owner.py) allows **any number of visits**, including repeated models. It does not assume an actor or identify any model from counts alone.

1. Reconstruct group lists in file order after merging. The PreShell copy list is built in increasing file order at 0051D2A7–BD. Copied IDs are assigned in increasing merged ID order at 0051D453–78. At 0051D8CA–DF, 0051D996, 0051D9E5–0051DA0D and 0051DD1E–36 the generated lists are appended in batches of up to 500. Capstone and headless Ghidra agreed on another 205 starts in Batch, Insert, Capacity and Descend.
2. Compute the possible omissions as sums of entire group sizes up to four. For every combination of submitted and omitted totals, store a bit per achievable point total through 372. A visit advances all three counts. Unrestricted repetition deliberately admits trees the runtime could reject.
3. For each candidate, require three distinct merged IDs. Apply the [earlier-face connectivity test](CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces) to earlier entries in its group and to earlier groups too large to omit. Relaxing other earlier groups can leave false positives. Join prefix and suffix totals around the owner to require exactly 372 points, 628 submitted and four omitted. This constrains the starting point cursor as well as the owner.
4. With a verified [12-byte incident triple](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve), append `--indices A B C` to the archive command below, replacing A, B and C with the signed decimal IDs in gather order. All three must equal the modeled ordered corners plus **the same feasible cursor**. Without indices the audit lists first-face candidates and counts the wider set. With indices it prints every surviving position. Neither mode needs a dump transferred to the Mac.

An independent queue expansion matched 13,123 reachable totals across 74 artificial submissions. The search retained all 74 planted owners. A two-member artificial archive required five visits and had one matching first-face candidate. A separate case admitted two orders with the same IDs. Even a precise triple need not uniquely identify its owner.

## Not verified

No game asset, dump or original archive was available for this review. The original 113-member result is historical. The new count predictions have only been exercised on artificial records. Actual header variants, frame and group layouts, +94, tags, dispatch, live group tuple contents and any other writers remain unverified. The alternate .FMF path is outside this model.

## Assumptions

Run `python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"` on the existing private archive. The [audit](model_counts.py) checks each SSM against the manifest before reading it. It retains the source index audit if the later layout fails. A nonzero exit marks incomplete coverage. Compare the original header combinations and the predicted combinations, each with one to four entries allowing repeats. Aggregate sizes cannot establish an actor or a legal attachment list.

The [count model](ssm_counts.py) assumes positive frame count, +94 zero, finite ordinary XYZ, valid original indices, unchanged lists and counts that fit signed words. It groups vertices by the entire sequence of positions. Kind 1 uses float triples. Kind 2 uses signed shorts with factor 1/64 (0051AAAD–0051AB44, constant 005C5360). For equality the exact common factor cancels. Unordered x87 comparisons are excluded. The model treats group bit 400 and the PreShell key as loaded, requires exact body consumption and limits decompression to 64 MiB as an audit safeguard. Any unhandled member must be reviewed before using a negative count result. Nothing here changes the original files.
