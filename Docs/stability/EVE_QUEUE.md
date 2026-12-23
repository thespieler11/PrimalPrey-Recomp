# December queue provenance and surface reuse

## Verified

**The two submission callers have different roles.** The temporary object at 004FDDB2 cannot pass the reviewed shadow gate with its original fields. The other call at 00509D06 and its descendants are the priority for identifying the queued object. The alternate arm can forward a child. Its only direct packet store replaces the descriptor pointer.

The [image trace](clip_records.py) checks the local branch constraints and direct packet accesses. The [incident reader](../../incident.py) reports the minimum number of lower surfaces already occupied at scan entry for each candidate child. Reproduce with the [December readers](EVE_DECEMBER.md#results) and the following offline checks.

```powershell
python -B Docs/stability/clip_image.py --trace
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

### Narrowing the submission path

The render path ending in return 0050A2F6 calls the reset, optionally 004FBF70 or 004FAF00, then 00509AA0, 004FD2C0 and 0050A660. This review distinguishes the two direct calls to 00501660 in the final two submission routines. It does not exclude callbacks or other queue writers.

| Call | Input and effect |
| --- | --- |
| 00509D06 | 00509C65–89 reads the count at parser +4739C and a word index from +47388. The indexed head at +71F0 leads to nodes linked at +8. A node with bit 0 clear at +4 supplies its first dword directly. Otherwise 00509CE6 calls parser +4200. A nonnull descriptor with bit 0 set at +0C replaces packet +0 before submission. |
| 004FDDB2 | The temporary descriptor starts at ESP+7C before pushes. After the clear at 004FDCC9, the stores at 004FDD4A, 004FDD67 and 004FDD6F set signed words +5C, +58 and +5A to 0, 0 and 2 respectively. The adjusted addresses at 004FDD97–AB put the descriptor into packet +0 and pass depth zero. |

At 005016BA the temporary descriptor stays on the +58 zero arm. Both entries to 00502DD2 reload the saved descriptor, at 00502DCC or 0050332B. The reaching ESI definitions are zero clears at 00501E74, 00501F94 and 00502DD0. A type of 2 misses the type-1 equality at 00502DEC and takes the type-zero mismatch at 00502E01 if reached. The signed zero child count takes 00503FC6 past recursion. Following both successors of every other local conditional leaves no path to the append, the recursive call or the alternate arm. This does not exclude other drawing work by that descriptor. In particular, later work could still replace global scratch.

### Repeated cells versus repeated keys

Three list-building sequences check a marker byte at parser +471F4 indexed by EAX. A nonzero byte skips the append. In each interval below there is no call or write to EAX or its subregisters between the check and the mark. A nonempty head at +71F0 permits appending AX to the array at +47388.

| Marker comparison | Cell index write | Marker set to 1 |
| --- | --- | --- |
| 004FA094 | 004FA101 | 004FA120 |
| 004FA379 | 004FA3E6 | 004FA405 |
| 004FA65E | 004FA6CB | 004FA6EA |

With unchanged markers and cell IDs fitting 16 bits, revisiting the same cell through these sequences cannot by itself repeat the cell in that list. This does not establish unique descriptor keys. At 004E6537–5A a 12-byte node is allocated, pointed at the old head and published without a local comparison of existing keys. Multiple nodes, callback results or a descendant also submitted separately could still yield the same descriptor. No duplicate observed in live memory.

### Alternate arm and packet lifetime

00504C05 accepts +58 equal to 1 and requires a nonnegative +1C. At 00504C1A–38 two 16-dword copies take packet +4 and +44 into the per-depth matrices. They read the packet. The trace covered 4,919 instructions before the common epilogue, including ten packet pointer loads. In addition to the two copy addresses it found 65 direct field reads, one store to +0 at 00509A73 and one push of that pointer at 00509A77. No explicit displacement addressed parser +47294, +47330, +4735C or +47364 on this arm.

The child loop at 00509A5A–86 loads a descriptor from +64, increments depth and passes the same packet to 00501660 at 00509A7A. Both this loop and the first arm set +0 again before the next child. At 00509CF9 the outer loop replaces +0 before the next top-level submission. The first arm's [normal restoration](EVE_ATTACHMENT.md#root-packet-initialization) handles the position matrix and scale after its child loop. I found no direct alternate-arm store that substitutes an old position matrix or scale. The descriptor pointer alone may still identify the last descendant after a return.

The check follows direct packet registers and both sides of branches. It assumes the reviewed stack cleanup and preserved registers. A partial write to a pointer register invalidates the base. For example 005093FF spills a register after a low-word change, and 00509459 and 00509867 read only the low word of that spill. Derived pointers, indirect aliases and callee side effects need separate review.

### How many surfaces were already occupied?

The [saved scan fields](EVE_DECEMBER.md#results) give candidate root ordinal 4, selected surface 4 and six queue records. These are different indices. Before the root scan, 0050A66D–8D changes occupied status 1 to 2 across 56 surfaces. The record pass can mark a surface 1 again at 0050A749. The loop at 0050A777–A8 clears remaining status-2 entries. Resolution then marks selected children −2 at 0050AA31. The root scan requires −1 at 0050AACA.

The scan starts at surface zero and advances past occupied entries. Each preceding record can newly occupy at most one surface. Selecting slot 4 requires that all four lower slots have been occupied. If the child is among records 0–3 and still marked −2, at most three earlier records could have filled them. This gives a necessary lower bound independent of the [fresh append argument](EVE_STREAM.md#assumptions).

| Candidate positive child ID | Minimum lower slots already occupied at scan entry |
| --- | ---: |
| 1, 2 or 3 | 1 |
| 5 | 0 |

In general subtract the root ordinal from the slot number, add one if the child precedes the root, and take the maximum of that result and zero. [Synthetic checks](test_clip_packet.py) compare it with enumerating retained slots and earlier draws on small queues. Zero is a lower bound. It does not imply that no surfaces were retained.

### What would allow retention?

At 0050A6C2 the record needs nonnegative prior status. 0050A6CB and 0050ABA9 both import WINMM timeGetTime. The former precedes a signed comparison of the 32-bit difference between the timer and record +90. The latter supplies the timestamp written at 0050ABB3 **after** the draw returns. The [append stores](CHILD_PROJECTION.md) do not refresh +90.

| Queue type | Captured threshold | Retention condition for an existing valid surface |
| --- | ---: | --- |
| 0 | 0 ms at 00792460 | Signed difference ≤ 0 |
| 1 | 100 ms at 005FCE50 | Signed difference ≤ 100 |

For types 0 and 1, +0C points to the instance whose +5C supplies status. The timestamp belongs to the queue record. A reused record can therefore compare a different object's old timestamp. A zero threshold still allows an equal tick or negative signed difference. The dump lacks the timestamps and prior statuses needed to count actual retentions.

**Ordering matters.** 0050AB46 stores the selected slot into queue +94 before 0050ABA3 dispatches the draw. 0050ABB9 updates the instance status only after the draw returns. The separate pass at 0050AC1F–0050B143 reads queue +94 over a fixed 56-record span (stride 230 hex, end 7A80 hex), skipping negative entries. It is downstream of this draw in the current scan. Its span does not establish the number of submitted objects.

## Not verified

No live child ID, instance status, timer age, descriptor fields, first bad dimension write or actual packet reuse recovered. The temporary descriptor could have affected later scratch without appending. The [fault mechanism](DECEMBER_CAUSE.md) remains independent of these submission constraints. A one-lookup correction still predicts a closing-edge read at 00528DDF in offline replay. No gameplay, configuration change or fix claim.

## Assumptions

With the same six records and root and slot both 4, stable status marking and no intervening surface writes, **no retained lower surface implies child 5**. Under the saved actor-only settings, if the receiver matches those settings, this gate supplied all entries and every nonnegative prior status had strictly positive signed elapsed time, the retention path is unavailable. This is a conditional route to ID 5 even without assuming fresh parent-then-child insertion. The config alone cannot establish those facts.

For existing matching evidence, inspect root +7C and the first resolved signed ID before relying on a slot prediction. A value 1–3 calls for a retained lower surface or a failed assumption. Distinguish pre-scan occupation from slots allocated earlier in the same scan. For 5, compare the [stream and matrix checks](EVE_STREAM.md) and independently test both child dimensions. Do not discard other IDs based on the threshold alone.
