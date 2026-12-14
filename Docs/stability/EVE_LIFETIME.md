# December 608 · queue lifetime and slot history

## Verified

**The saved status pointer gives an independent check on the root.** The [incident reader](../../incident.py) finds 0E8C4774 at 001AFBA0. For types 0 and 1 this predicts **0E8C4718** in root +0C. Type 2 would use 0E8C4774 in root +8C directly. The dump contains neither the full queue nor any part of it. These predictions are conditional and specific to this exception.

From the lane root, run the [baseline readers](EVE_DECEMBER.md#results) and these offline diagnostics.

```powershell
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --queue --pose
python -B Docs/stability/clip_image.py --trace
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

### What the saved stack still supplies

The [resolver check](clip_records.py) follows stack adjustments through the 326 instructions from 0050A7B0 to 0050AC17 exclusive. Four references to scan ESP+28 belong to the earlier request loop. The root scan replaces that local at 0050AAC6 and reads it at 0050ABAF after the draw. At the fault the earlier resolver index has already been overwritten.

- For a non-type-2 record, 0050AABE–C1 loads record +0C and adds 5C. The separate branch takes record +8C at 0050AAB6. Both converge on the pointer store. The call requires the addressed signed word to equal −1 at 0050AACA.
- Queue +94 gets the selected surface slot at 0050AB46. Both dimensions come from the same table index at 0050AB4C–60. The draw at 0050ABA3 has not returned in the captured stack. The timestamp store into +90 at 0050ABB3 and the status-word update at 0050ABB9 are still ahead. **Do not interpret root +90 as this draw's timestamp** or require the instance status already to be 4.
- The [earlier frame evidence](EVE_QUEUE.md) gives six active records, root 4 and slot 4. Scan ESP is 001AFB78. Its +28 local is 001AFBA0. The item at that address is a pointer, distinct from both the queue record and the field written at +94.

The [coverage check](clip_history.py) intersects all 1,556 memory descriptors with the 80-record allocation including its count prefix, [0E8B7010, 0E8C1F14). It finds **0 of 44,804 bytes**. Of 14 aligned dword locations with values in that range, ten point numerically into the active six. All ten fall inside root 4. No such aligned value supplies an independent child address. Numeric coincidences are possible. This check neither follows those values nor rules out an index-based reference.

### Which writes can persist?

The [existing census](DISPLAY_RECOVERY.md) accounts for 36 references using literal displacement +47294 in executable sections. The [lifetime checker](clip_lifetime.py) follows explicit register definitions over both outcomes of conditional branches, including loops and partial writes. It checks the defining instructions for both receiver and value. Calls are assumed to return normally and preserve the nonvolatile registers.

| Direct store to parser +47294 | Reaching value on reviewed paths |
| --- | --- |
| 004DBBB6 | Constructor EBX cleared at 004DB73B |
| 004DCDD8 | Mode 2 cleanup EBX cleared at 004DC8EB |
| 004DD57F | Mode 1 cleanup EBX cleared at 004DD4F0 |
| 004F367A | EDI from block +4 at 004F365D or zero at 004F3675 |
| 0050D296 | EDI from block +4 at 0050D279 or zero at 0050D291 |

Both nonnull cleanup branches pass destruction callback 00513BC0 and stride 230 hex, then pass the address four bytes before the array to the release routine. The [allocation and append checks](CHILD_PROJECTION.md) establish the untouched dimension fields. The two initialization loops store −1 at +94, separate from both dimensions.

After the root scan, 0050AC17–0050B150 reads queue +94 then switches to the surface pool at +47298. Across 328 instructions, all 36 explicit non-stack stores with a register base other than EBP trace to different parser buffers. Three go through +47290 and 33 through +47358. The four EBP stores update +4732C or +47350. One call targets 004F30F0 and three use 0079E0B0. This classification excludes implicit aliases and callee effects from its scope.

**Consequence for the [fitted pose](EVE_POSE.md).** If a given slot ever reached both ordinary root dimension stores during the same allocation lifetime, the pair was equal. A later counter reset, append, child marking or direct post-draw store in the reviewed paths cannot turn it into the two unequal fitted scales. Mere reuse of a previously sized root is insufficient. Investigate a slot never sized as a root since allocation, another writer, or an incorrect attribution of the projected points. This conclusion concerns the same physical slot, even when the actor changes.

### Optional comparison with existing matching evidence

Only for a second dump of the **same exception**, add `--heap "actual-file.dmp"` to the command with `--queue`. This is an opt-in extension to the [binding comparison](clip_heap.py). It reads only fixed addresses in the file. It never follows a pointer obtained from a queue field.

1. Require the existing crash, register, code and frame checks. Require the binding, ordered IDs 357–359, and their 24 bytes to match the original extreme stack copies. Compare additional stack windows, including the status pointer and resolver evidence.
2. Match parser +47294 and +47330, the array count prefix, the root status address by type, and root +94 and the two 64 dimensions. Root +70, +80 and +84 must all be 1 for this one-request model. A captured status other than −1 conflicts with stable state before the call returns.
3. The resolver clears each record's list at 0050A7C4–EE before checking +70. The saved last requester is 4. Slot 5 cannot have a positive request count or a surviving nonzero +7C, +80 or +84 in this model. Missing fields remain unknown.
4. For candidates 1, 2, 3 and 5, reject an earlier equal +6C key, including slot zero. Check for −2 at +94 from 0050AA3C, then compare +228 and +22C independently with the fitted raw intervals. A −2 marker can come from a different requester. Multiple candidates can match. Missing fields or keys cannot establish a match to the actual resolved ID.
5. For slot 5, compare the +98 cursor delta to 341 or 682 under the [direct-append assumptions](EVE_STREAM.md). This last check does not apply to a different traversal.

## Not verified

The slot comparison has synthetic coverage. Using the preserved minidump itself as a negative control stops at the missing binding. There is no new heap evidence. The child ID, actual scale words, lifetime of the live array, unobserved writers and first bad write remain unknown. The upper read through ordinal 608 and predicted second read at 00528DDF are unchanged. No fix or gameplay reproduction.

## Assumptions

Use the preserved build, intact stack slots and stable receiver, table and list contents. Assume disjoint buffers and ordinary returning calls. Literal field searches and explicit store tracing do not capture computed aliases, external writes, arbitrary memory corruption or other threads. The scale tests apply to one fitted pose and the recorded precision. Another pose could require different intervals.
