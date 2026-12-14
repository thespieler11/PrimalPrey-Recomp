# Can model loading explain three out-of-range indices?

## Verified

**The two count-changing paths examined preserve valid local indices under the conditions below. They can change which models fit the observed capacities.** The earlier [header search](VERTEX_PRODUCER.md#offline-model-and-count-cross-check) cannot exclude a model on size alone. This finding concerns the [second upstream hypothesis](DECEMBER_CAUSE.md#confidence-and-falsifiers).

Capstone and Ghidra agreed on 982 additional instruction starts in eight blocks of the [pinned EXE](CLIP_IMAGE.md). Addresses and offsets are hex. File offsets and array counts given as decimal are labeled. The following names describe observed operations.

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

## Not verified

No game asset, dump or archive was available for this review. The original 113-member result is historical. The new count predictions have only been exercised on artificial records. Actual header variants, frame and group layouts, +94, tags, dispatch, the later processing in 0051C120 and any other writers remain unverified. The alternate .FMF path is outside this model.

## Assumptions

Run `python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"` on the existing private archive. The [audit](model_counts.py) checks each SSM against the manifest before reading it. It retains the source index audit if the later layout fails. A nonzero exit marks incomplete coverage. Compare the original header combinations and the predicted combinations, each with one to four entries allowing repeats. Aggregate sizes cannot establish an actor or a legal attachment list.

The [count model](ssm_counts.py) assumes positive frame count, +94 zero, finite ordinary XYZ, valid original indices, unchanged lists and counts that fit signed words. It groups vertices by the entire sequence of positions. Kind 1 uses float triples. Kind 2 uses signed shorts with factor 1/64 (0051AAAD–0051AB44, constant 005C5360). For equality the exact common factor cancels. Unordered x87 comparisons are excluded. The model treats group bit 400 and the PreShell key as loaded, requires exact body consumption and limits decompression to 64 MiB as an audit safeguard. Any unhandled member must be reviewed before using a negative count result. Nothing here changes the original files.
