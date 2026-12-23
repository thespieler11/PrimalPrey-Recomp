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
3. For each candidate, require three distinct merged IDs. Apply the [earlier-face connectivity test](CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces) to earlier entries in its group and require one feasible set of whole earlier groups to omit. Join prefix and suffix totals around the owner to require exactly 372 points, 628 submitted and four omitted. This constrains the starting point cursor as well as the owner.
4. With a verified [12-byte incident triple](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve), append `--indices A B C` to the archive command below, replacing A, B and C with the signed decimal IDs in gather order. All three must equal the modeled ordered corners plus **the same feasible cursor**. Without indices the audit lists first-face candidates and counts the wider set. With indices it prints every surviving position. Neither mode needs a dump transferred to the Mac.

An independent queue expansion matched 13,123 reachable totals across 74 artificial submissions. The search retained all 74 planted owners. A two-member artificial archive required five visits and had one matching first-face candidate. A separate case admitted two orders with the same IDs. Even a precise triple need not uniquely identify its owner.

### If 608 must start a visit

Use **If 607 and 608 require a visit boundary** when the counters and scratch reconstruct 607 and the [active endpoints](PROJECTION_STACK.md#separate-the-polygons-without-estimating-the-origin) or another checked scale comparison separates the two visits. Unlike the two-visit search below, this line allows any number of earlier or later visits. A zero count challenges that combination of assumptions. It cannot identify which assumption failed. The broader first-face count does not require a distinct triple at 607.

For the last visit that emitted faces before 608, the [search](clip_owner.py) forces the last selected group to end in three distinct merged IDs. It charges hidden groups, the entire skipped suffix and any earlier omissions in that same visit. For each feasible number of submitted faces s it joins the visit to an arbitrary prefix of exactly 608 − s submissions using the remaining budget. An intervening visit with points but no submitted faces can be moved before this final emitter without changing the cursor at 608 in this relaxed model. The method then joins the 608 owner and suffix as above, requiring the first submitted face in that owner. The suffix can consume up to 19 submissions.

The [command](model_counts.py) counts distinct ordered triples over **all** remaining vertex cursors, printing them when at most twelve survive. With no supplied IDs these are predictions to compare with any later evidence. With verified IDs the search tests only that triple. One triple can describe several different models. Check the separate frame-restricted result when present.

A synthetic example with four earlier visits and one final owner predicted (360,361,362). Repeating the last corner of the only possible 607 excluded that owner while the broader search still admitted it. I also compared the possible prefix totals with every three-visit sequence allowed in 50 seeded artificial cases. These tests exercised the count and order constraints without a real archive.

### Can the selected groups coexist in one frame?

**A frame hiding five faces cannot participate anywhere in this submission.** Each visit uses one frame for the visibility test. A nonzero byte makes a group eligible for further checks. Zero forces every face in the group to count against the four omissions. A model may have each group visible somewhere and still lack a frame in which enough groups are visible together.

| Stage | Evidence in this build |
| --- | --- |
| Load | Both frame paths read model +86 bytes immediately after the frame name. At 0051A8C9–E8 and 0051AA5B–7A the copy goes to frame +18, one byte per group. The frame array is at model +1C. |
| Append PreShell groups | 0051DD3C–EA walks the existing frames. 0051DD81/85 preserves the original visibility bytes. 0051DDA0–AF fills new bytes with 01 and 0051DDC1 publishes the new array. No generated group is forced hidden by this step. |
| Choose | The submission arm at 005016C0/CE obtains H from the submitted object and the model from H+4. The animation path at 00501747–58 reads a signed frame ordinal from the sequence and indexes model +1C. The other path at 005017D0–DE uses H+0E directly. Both store the selected pointer in H+68. The next frame, when present, is at H+6C. |
| Use | 00502EB2–CB copies H into record +0C. Both 00512C2A–34 and 0051271E–28 follow H+68, then frame +18, and test the indexed byte for zero. Neither uses the next frame for this test. The group loop at 005126FD–0051275C contains no calls. |

Ghidra instruction P-code and Capstone agree on the added [review windows](CLIP_IMAGE.md), including 480 instruction starts. The [archive reader](ssm_counts.py) retains the zero bytes as sets of hidden group ordinals. The [search](clip_owner.py) keeps the original group numbers, point counts and prepared face totals, removes hidden groups from consideration and charges their cost exactly once. It can discard a frame hiding a superset of another frame's groups. Other eligibility tests can still omit any visible group. It admits different frames on repeated visits and allows unreachable animation frames. These relaxations can leave false positives.

Compare the original candidate report with **one archived frame per visit**. The second report applies to all visits including those before and after 608. It repeats both 607 alternatives and the optional ordered ID test. If every model has a frame showing all populated groups, the two searches are equivalent and the tool prints only one list. A loss of candidates tests this specific visibility model, including the assumption that frame data and group ordering survived preparation. No current frame or active animation can be inferred from the archive.

I ran the complete command with two artificial members. The root used all four omissions. The child had two groups of ten, each visible in a different frame. The original search admitted the pair and the frame check excluded it. Adding one frame with both groups visible retained the pair. The same results held with the predicted IDs supplied. The omission totals also agreed with all 64 group selections in each of 200 seeded four-frame cases.

### All earlier connections share four omissions

At 00512787 a single group bit gates the whole face loop through 00512817. Only after that loop does the group cursor advance at 00512821–32. A single omitted group costs its full face count. **Two earlier groups of three faces each that independently connect corner three to corner one cannot both be suppressed.** Previously the audit ignored each when four omissions were available. That could list a model even though an earlier edge had to reach the bad lookup.

For each proposed number of omissions before 608, [the search](clip_owner.py) finds an earlier path between opposite sides of the X limit. Every feasible selection must remove at least one group on that path. Try those groups in turn, charging each once, and repeat with the remaining budget. A path made entirely of mandatory faces ends the search for that branch. Once disconnected, any additional whole groups that spend the exact balance are safe to remove. Each step removes at least one face, so depth is at most four. This tests existence under arbitrary group masks. It cannot validate the live eligibility flags.

On 200 seeded synthetic cases, all five budgets agreed with exhaustive group masks and independent X assignments using the edge predicates. The archive command with and without exact IDs excluded an artificial two-visit case with two three-face bridges. Reducing each bridge to two faces and keeping totals fixed admitted the planted pair. No actual archive was used.

### A four-byte test for exactly two visits

**Read 001AF7D8 in the existing dump.** If it is zero, and the conversion return and saved registers really belong to this submission, the producer visited exactly the root and one direct child. This does **not** require the resolver extent, a root ordinal of zero or knowing the last requester. It constrains the traversal of this root, not the number of records in the queue.

The reason is a collision between two stores verified in Ghidra instruction P-code and Capstone.

- The [nested frame](VERTEX_PRODUCER.md#additional-checks-for-the-existing-december-dump) has ESP = 001AF7D8 after the saves. The second conversion CALL at 005126C4 puts **005126C9** in 001AF7D4 on each vertex. That is the reported value. A nonpositive vertex count skips the conversion loop at 00512596.
- After all vertices and faces, every resolved grandchild requires 00512871 to load the shared matrix from ESP+38. The first PUSH at 00512879 writes **0E8B79B0** to **the same 001AF7D4**. The remaining arguments and recursive call are below it. Returning restores ESP without restoring the old word. Unresolved FFFF entries skip that push. No subsequent conversion in this direct child can restore the earlier return PC.
- At 00512842 the root starts EDI at zero, incrementing once per list position at 005128B5. Each direct child saves that EDI at 001AF7D8. Check 001AF7DC/E0/E4 against 001AF860, 001AF870 and 0EB75020. A final position of zero means no earlier direct child and no later successful call. The surviving conversion then implies this only direct child had vertices and made no recursive call. It may still have had unmatched requests.

A positive final position is weaker. Earlier resolved children may have had descendants, and the last direct child could have skipped its own vertex loop. The return can also be stale from another submission or coincidentally reproduced by a polygon store. A missing or conflicting save is inconclusive. This is a conditional test, **not a recovered zero**.

**Consequence for H1.** Under the [ordinary root bound](CHILD_PROJECTION.md#arithmetic-controls), unchanged valid indices and the child-scale explanation, 608 must belong to that last child. The child must emit **at least 20** faces. If independent evidence separates 607 from 608 it must emit **exactly 20**, have 20–24 prepared faces, and follow a root with 608–612 prepared faces. Their counts must sum to 632. With just two visits every predicted index at 608 equals the corresponding ordered child ID plus **372 minus the child's prepared vertex count**. No search over other cursors is needed.

The [historical header audit](VERTEX_PRODUCER.md#offline-model-and-count-cross-check) found no two-entry fit. So this version requires a change from raw header totals or a failure of the archive or traversal assumptions. The standard archive command now prints a separate **conditional two-visit** subset. It uses prepared totals, whole-group omissions shared across the two visits, the earlier connectivity exclusions and optional exact indices. It reports predicted triples for comparison only. Zero candidates with complete coverage would exclude this combination of assumptions even without a heap. Other asset paths, a stale save or different preparation could still account for the discrepancy. No inference about a specific actor follows.

I ran the full command with a two-member artificial archive, 610 and 22 prepared faces, two omissions each. It returned the planted pair and the expected ordered IDs. No real archive or new dump values were available.

### What changes if the previous polygon belongs to 607?

Use the additional archive line **If 607 matches the reconstructed polygon** only when the [stack checks](DECEMBER_CAUSE.md#what-can-the-original-minidump-still-answer) support the three ordered pairs (26,74), (25,74), (34,75) with a stable X limit above 34. The two-visit assumptions still apply. The main search remains independent of that attribution.

**All six IDs must be distinct. Even without a shared ID, an earlier chain from any vertex of 607 to either high-X vertex of 608 would contradict the fault order.** Each of the three previous X values is strictly below the upper limit. A path through earlier faces would put a high X in that same component. A path to corner three alone is allowed.

Within one group, 607 is the preceding entry. At a group boundary the search tries each possible last emitted group, charging every intervening omitted group against the same budget. If 608 starts the child visit, the preceding triple must be the last emitted root face with three distinct IDs. Root and child use separate point ranges. The output labels each proposed pair if any compatible selection exists. An independent [test](test_clip_models.py) compared 300 seeded synthetic arrangements across five budgets against exhaustive group masks and assignments of the remaining X coordinates. It also checks omission at the root boundary. This test can reject candidates without a translation estimate. It cannot establish which record was used.

### What if 607 was rejected in X?

The [two zero counters](DECEMBER_CAUSE.md#what-if-both-counters-are-zero) select a different subset. Keep the two-visit premise and an ordinary root. Its nonnegative X inputs lie strictly below the upper limit. Every emitted root triangle contributes a polygon, even with repeated vertices. Therefore the child must already have started by 607 and must have **at least 21 submitted faces**. The archive line **If 607 was rejected in X** excludes a child start at 608.

Use the narrower **with distinct final root IDs** count only if the published polygon belongs to this draw and it cannot share the child's scale. Under those conditions the last nonempty polygon is the last submitted root triangle. The [filter](clip_owner.py) requires a nonempty root and tries each possible final group. Its last triple needs three distinct merged IDs. All later root groups must be omitted. The earlier groups must spend the rest of the root budget exactly, calculated as the prepared root count minus the child's start ordinal. This preserves the same split of four omissions across the two visits. A zero result challenges the combined assumptions.

Each earlier child triangle would need all X values strictly negative or all above the upper limit. The existing connectivity test already permits such an assignment for each disconnected component, placing any component containing the third corner of 608 on the negative side. The archive has no evidence that a particular projection achieved those magnitudes. On 200 synthetic arrangements both filters agreed with enumerating all 64 root group masks per arrangement.

## Not verified

No game asset, dump or original archive was available for this review. The original 113-member result is historical. The new count predictions have only been exercised on artificial records. Actual header variants, frame and group layouts, +94, tags, dispatch, live group tuple contents and any other writers remain unverified. The alternate .FMF path is outside this model.

## Assumptions

Run `python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"` on the existing private archive. The [audit](model_counts.py) requires the ZIP and manifest to list exactly the same SSM paths and checks each member hash before parsing it. The totals must match the [historical census](VERTEX_PRODUCER.md#offline-model-and-count-cross-check) of 113 models and 28,162 source faces including 29 animal models with 18,609 faces. Smaller artificial archives still exercise the search but exit nonzero. This guards against an incomplete archive and manifest agreeing with each other. It cannot authenticate their origin. It retains the source index audit if the later layout fails. A nonzero exit marks incomplete coverage. Compare the original header combinations and the predicted combinations, each with one to four entries allowing repeats. Aggregate sizes cannot establish an actor or a legal attachment list.

The [count model](ssm_counts.py) assumes positive frame count, +94 zero, finite ordinary XYZ, valid original indices, unchanged lists and counts that fit signed words. It groups vertices by the entire sequence of positions. Kind 1 uses float triples. Kind 2 uses signed shorts with factor 1/64 (0051AAAD–0051AB44, constant 005C5360). For equality the exact common factor cancels. Unordered x87 comparisons are excluded. The model treats group bit 400 and the PreShell key as loaded, requires exact body consumption and limits decompression to 64 MiB as an audit safeguard. Any unhandled member must be reviewed before using a negative count result. Nothing here changes the original files.
