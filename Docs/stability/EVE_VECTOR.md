# December receiver writes before face 608

## Verified

**The ordinary receiver append path gives no mechanism for changing the child dimensions.** The code uses the root record for the vector header. In the [two-entry reconstruction](PROJECTION_STACK.md), even the unused part of its backing allocation misses the entire queue. This narrows the search for what triggered the upper clip. The separate [ordinal lookup error](DECEMBER_CAUSE.md) still explains the read at 00528DCA.

Run `python -B Docs/stability/clip_image.py --trace` for the pinned image checks and `python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --queue --pose` for the dump and pose checks. Addresses and field offsets are hexadecimal. Counts and sizes below are decimal.

### Which record receives the writes

[Image checks](clip_vector_image.py) use candidate table 005C4AE4. The first argument enters ESI at 00512E37. The local control flow carries that definition through both passes to the +274 call at 0051319A. The [queue evidence](EVE_LIFETIME.md) identifies root 4.

| Stage | Evidence | Consequence for the dimensions |
|---|---|---|
| Recursive prepass | +284 at 00512E5A | Box output goes to the caller stack, then to root +194 through +1AB. The temporary vertex flags are separate. |
| Eight box corners | 00512ECF through 0051303B, three floats per corner | +1AC plus 96 bytes ends exactly at +20C, exclusive. |
| Reset before each corner | 00512F22 passes size 0 and growth −1 to 00516B50 on root +20C | Frees a non-null payload, clears +210, +214 and +218, preserves growth at +21C. |
| Corner intersection | +260 at 00512F37 | With parser +47268 equal to 2, two of eight direct calls to 00510540 remain reachable, at 0051101C and 005115AF. These are call sites, not hit counts. |
| Second reset | Hit path 0051304E through 0051307B | Releases the last corner payload if present and restores empty state before collection. |
| Projection | +268 at 00513087 | Stores angles at +220 and +224. The second ends at +228 exclusive. The 16-dword copy starts at +DC. |
| Collection | +264 at 0051316E | Only 00512104 of four +290 sites remains reachable on branch 2. Its candidate target is 00510820. |
| Surface construction | +26C at 0051317E | Uses the root vector as input. Publishes count and two distinct output pointers on the surface. |

Both intersection and collection have only stack destinations among the reviewed explicit stores outside callees. In the two append helpers, the ten explicit non-stack scalar stores per helper target only +210, +214 and +218. Each helper also has nine repeated string instructions in alternative copy and clear paths. The checks distinguish those instructions from header stores. Capstone instruction checks and branch traversal supplement manual review of the arguments and copy lengths.

### Could the prepass marks supply the words?

At 00512BD7–00512C08, the prepass allocates four bytes per vertex from signed model +8A and clears the flags. For each selected 12-byte tuple it writes a dword 1 at the slot for its first ID (00512C62). It releases the flags at 00512D9C before descending to the child at 00512DEF. The original output pointers are 001AFB30, 001AFB3C and the first-point flag at 001AFB27. The two boxes on the stack agree in the [projection checks](PROJECTION_STACK.md).

With dword alignment, neither a zero clear nor a mark of 1 could be the final full write supplying 4C575342–4C5753C0 or 5F505B42–5F505BC0. This value test is independent of the flag array address. It cannot rule out indirect effects of incorrect IDs, partial writes elsewhere or different runtime data.

The [archive reader](model_counts.py) now checks the modeled IDs after merging and PreShell handling, before any visibility filtering. Across 113 verified members, all 84,486 corners are within the corresponding flag array. In 111 models at least one corner reaches the last valid slot. The largest predicted flag allocation is 3,248 bytes. No archive member added PreShell faces under this model, so this run gives no direct coverage of generated groups.

The largest group has 4,608 corners. Even assigning one tuple to every corner would fit the signed 16-bit count stored at 0051D0FF and read at 00512C6F. [Tuple reuse](MODEL_REMAP.md) can only reduce this bound under the reviewed construction. A count overflow from ordinary group size therefore fits poorly. Prepared tuple contents at the crash are unknown.

### Capacity and offsets

Both append helpers allow an old count up to 482. Starting empty, a first append allocates one 32-byte record. With zero growth at +21C, a full buffer grows by the old count divided by eight, rounded down and clamped to 4 through 1024. Otherwise an append uses the available slot. The last admitted count of 483 would have 518 slots. This limit concerns receiving geometry, independent of the caster count of 628.

For two collection entries, the second allocation requests 160 bytes. It copies 32 bytes, clears the next 32, releases the first allocation and copies eight dwords into the new entry. Only the first 64 bytes of the five-slot buffer are used. At 005123BD the branch-two loop reads indices at +8, +C and +10 in each entry. Each output at surface +34 uses three 24-byte corners. The +38 output writes three 16-bit indices and three pairs of 32-bit values, covering [0,6) and [8,32) in each 36-byte record. Neither output uses the input's spare slots.

### Independent address checks

The [receiver check](clip_receiver.py) accepts the five loop residues at 001AFAF0 as branch 2, count 2. The third word minus 64 plus 12 predicts the vector base. The first word minus 72 predicts the second output base. At 0050AB35–A3 the fourth argument is parser +47298 plus 60 times the fifth argument. The stack at 001AFB70 holds surface 11DF01A8 and slot 4. The allocation at 004F765C and the scan at 0050A777 agree on 56 slots of 60 bytes.

| Modeled live span | Start | Bytes checked for overlap |
|---|---|---:|
| Queue including prefix | 0E8B7010 | 44,804 |
| Surface pool | 11DF00B8 | 3,360 |
| Receiver input at root +210 | 0EC232F0 | 160 |
| Output at surface +38 | 0F12D470 | 72 |
| Caster point capacity | 0EC59348 | 2,976 |
| Caster face capacity | 0EB75020 | 7,584 |

The [range check](clip_vector.py) finds six pairwise disjoint spans. The dump covers **zero bytes** in these spans. The 144-byte output at surface +34 has no recovered base and remains outside that result.

The state-2 cleanup scan calls +270 at 0050A78E. Its candidate target 00512170 releases +34 and +38 only when surface +30 is nonzero. The post-gather +280 target 00512E10 writes the 16-bit slot via root +0C then +5C. The fault occurs before that return. Neither operation releases the root input vector.

## Not verified

No recovered vector contents, live dispatch table, child slot, first bad write or fix. An extra dump of this same exception can be supplied with `--queue --heap` and its path. After the existing queue and stack checks, the reader compares parser +47268 and +47298, root +210 through +21C and surface +30 and +38. It tests the numeric +34 extent for overlap without following the pointer. A disagreement challenges the receiver reconstruction independently of the child comparison. Only synthetic fixtures exercised the positive path. Reusing the preserved dump stops at the missing binding.

## Assumptions

The loop completed and its residues survived. The reviewed candidate table applies, branch 2 stays selected and calls preserve nonvolatile registers. The constructor's zero growth survives. Allocations succeed and remain live and disjoint during use. The check does not exclude a stale pointer, a corrupted count, another writer, a different allocation history or side effects in unreviewed callees. The fitted unequal dimensions in [the pose](EVE_POSE.md) are predictions. The replay still predicts a read at 00528DDF if only the first upper lookup changes.
