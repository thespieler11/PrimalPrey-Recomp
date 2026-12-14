# Can display recovery explain the shadow queue?

## Verified

**A pending restore and a parser replacement are different events in the image.** The former has no direct shadow queue allocation in the method reviewed. The latter can publish a new parser, but the newly constructed state cannot enter the December draw. This narrows the proposed focus connection. It does not place a focus change in the incident.

### Two paths through the display check

All addresses and offsets are hex in the [pinned image](CLIP_IMAGE.md). At 00482182 the display routine consults +104 and +108 through 00402890 and 004028B0. With +104 nonzero, +108 selects between these two routines. Both get the object at display +4 through 00487020 and call its slot +68.

| +108 | Routine | Result that sets a flag and returns early | Later handling of the flag |
| --- | --- | --- | --- |
| Zero | 00482282 | 88760245 sets 0078F29C | 00482327–30 checks and clears it |
| Nonzero | 00482370 | 887600E1 sets 0078F2A0 | 00482410–21 calls 00482927 if set, then clears it |

On the second path 00482927 dispatches through the display object, an optional callback and the current parser. Parser slot +58 at 004829D5 maps through 005C4AE4 to 004DDB60. That six-instruction method takes parser +4210, then +34, and forwards to slot +1C on that object. It never directly reads or writes the queue pointer at parser +47294. Effects of the other calls remain open.

**Both routines separately test 8876024B.** At 00482322 or 0048240B that result calls 00480F26 **before** the flag test. Thus replacement and the flagged restore can occur in sequence. The early return by itself does neither. A file-wide search for each flag address as a little-endian dword found only its set, test and clear operands. Computed aliases remain possible.

### What a replacement would require

1. At 0048105E display cleanup calls through 00480CCA to 00405B7F. On the nonnull path the old parser receives +20, +18 and +04 with a deletion flag of one on the last call. The +04 target 00513A80 calls 004DBD90 and conditionally passes the receiver to 0059A966. The caller publishes zero through 004709AA. Separately the parser's mode-2 cleanup at +34 has an array release sequence at 004DCDAB–D8. I did **not** establish that every display cleanup invokes +34.
2. On successful setup, 004812A7 requests 473A0 bytes. The constructor at 004DB710 installs 005C4AE4 and clears mode +10, queue pointer +47294 and gate +84 at 004DBB65, 004DBBB6 and 004DBBE6. Publication at 00481310 follows another dispatch. Initialization and callbacks can change state.
3. The [mode 2 packet](SHADOW_QUEUE.md) at 0047AE48 uses slot +28 with arguments (2, packet, 0). This sets mode 2, **clears** +84 at 004DC34D and calls 004F3430 at 004DC46E. The [80-record allocation](CHILD_PROJECTION.md#what-writes-the-dimensions-before-recursion) is published at 004F367A. Even after that allocation the gate must open for the draw.
4. A separate +28 call at 0046E4BD supplies (2, 0, 4). Entry four at 004DC828 selects 004DC6B0. After the same nested +1C operation as the restore method it explicitly sets +84 to one at 004DC6BF. The standalone +58 method lacks this store. These are candidate dispatches, not a recovered sequence of calls.
5. The [recorded hunt return](VERTEX_PRODUCER.md) 0041CC34 follows a +50 call. At 004DD8C0 a zero +84 returns immediately. With a nonzero gate, mode 2 jumps to 0050A280. It calls 0050A660 at 0050A2F1, matching the next return. **A freshly cleared gate would have skipped the pass.** A theory involving replacement must explain reactivation or continued use of a different receiver.

### A check using the original dump

The existing [incident command](DECEMBER_CAUSE.md#what-can-the-original-minidump-still-answer) now compares fixed locations without following pointers. At 00470986 the getter returns 0078EFC8. Its +10 setter and getter are 004709AA and 00408DB0. The +0C getter is 00410BD0. The hunt prologue at 0041C68D consumes E4 bytes below EBP, including saved ESI and EDI. With return 0041CC34 at 001AFBD0, EBP is 001AFCB8. The two local stores are at 0041C6DA and 0041C6E9.

| Compare | Interpretation if intact |
| --- | --- |
| **0078EFD8** vs **001AFC98** | First choice, four extra bytes. The [published hunt local](VERTEX_PRODUCER.md) is 0F680048, also at 001AF810. A different global or null would challenge unchanged publication during the draw. It would prioritize receiver lifetime before assigning stale dimensions to a specific record. |
| 0078EFD4 vs 001AFC80 | Compare the display object too. If the setup packet still has size 2C at 0078F238, compare its display at 0078F240, stored at 004813F3. A stable display can still have a replaced parser. |
| 0078F29C and 0078F2A0 | A one is consistent with a pending flag on that path. A zero permits both a completed recovery and no event. Neither value dates the event or establishes loss of focus. |

The [Ghidra script](ghidra/ClipReview.java) and Capstone agreed on 1,048 additional starts across 26 blocks. The image checker validates all five mode targets. The reader treats missing globals as unavailable and only compares pointer values.

### Can the gather switch arrays during the face loop?

**I found no ordinary rebind from the first face through 608.** This lowers the priority of a routine receiver change relative to checking the stored point values and actual indices. It does not rule out an earlier error, an indirect write, another thread or a receiver that was already wrong on entry.

The [image checker](clip_image.py) searches every byte alignment of both executable sections for each four-byte displacement. It matches locations to the decoded operands in the review windows and checks writes separately. Counts below are decimal. Thirteen additional matches were unrelated. Seven cross a byte displacement and immediate, five address stack locals, and one is a CALL displacement. Computed addresses, copies and overlapping stores at other offsets are outside this test.

| Field | Reviewed references | Direct stores, hex |
| --- | ---: | --- |
| Parser +47294, queue | 36 | 004DBBB6, 004DCDD8, 004DD57F, 004F367A, 0050D296 |
| Parser +47330, queue count | 26 | 004FE44C reset and 0050306D append |
| Parser +472A0, texture renderer | 13 | 004DC554 on the mode 2 setup path |
| Renderer +403C / +4040, points / count | 5 / 2 | Constructor 00528A9C / 00528AA2, setter 00529F18 / 00529F1E |
| Renderer +4044 / +4048, faces / count | 5 / 8 | Constructor 00528AA8 / 00528AAE, setter 00529F38 / 00529F3E |

All three quality tables use **the same two binding methods**. The calls at 00512AAF and 00512AC0 pass the point and face allocations and their counts. The caller reloads the renderer for each. At 00512ACF/D5 it takes the table into EBX. After the imported conversion at 00512ADD it reloads the receiver into ECX at 00512AE2 and calls through **the earlier table** at 00512AE9. Thus saved table 005C56A4 and actual receiver 1159D310 are separate evidence. A receiver change across that call could make them disagree. There is no observed change.

The gather puts ECX in ESI at 0052993B. The three indirect clears precede the first face. From 00529A09 to the back edge at 00529A77 the only call is the direct fill. Its descendants here are the polygon builder, horizontal clip, scan and vertical clip, all reached by direct calls. None calls a setter or any external routine. ESI is saved and restored by the fill. Both bases are loaded **once per triangle** at 00529A09 and 00529A15. All three point reads use that same EAX base, including the final Y load that replaces EAX. A switch between two corners cannot be explained by a normal reload. The [span bound](DECEMBER_CAUSE.md#could-an-earlier-shadow-fill-have-painted-the-bad-pairs) separately checks the indexed row writes.

### Which allocation could reach this draw?

- Mode 1 goes through 004DC31F → 004DC6CE, sets +10 to one and calls 0050D200 at 004DC790 on case zero. This accounts for the **second** queue allocation at 0050D257 and publication at 0050D296. Its normal +50 dispatch goes to 0050DE60. The December path instead requires mode 2, which allocates through 004F3430 and publishes at 004F367A. The other allocation alone cannot explain a second queue during this draw.
- In the reviewed +34 cleanup, mode 1 clears the queue at 004DD57F and mode 2 at 004DCDD8. Mode 2 also passes one to the renderer's first virtual method at 004DD4C5. With table 005C56A4 this reaches 00529E20. It releases the span allocation at 00528B82, zeroes +404C/+4050, restores **base** table 005C5674 at 00528AC0 and releases the object at 00529E30. The reviewed path does not explicitly zero parser +472A0. It clears mode and the draw gate.
- Consequently, a completed cleanup followed only by reopening the gate is a poor fit. It would leave the queue cleared, and the destructor would not leave the recorded 2× table on an unchanged object. Reinitialization or storage reuse changes the question. This does not show that cleanup happened or that a released object was used.

**Only on a mismatch** in the [first heap decision](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve), two optional dwords in existing matching evidence can separate a publication change from a binding discrepancy. Compare parser +472A0 at **0F6C72E8** with 1159D310 and the first word of **1159D310** with the saved table at 001AF814, expected 005C56A4. Use the documented December parser and fault EAX directly. Do not follow a new pointer. Agreement cannot exclude same-address reuse or a transient switch. The published dump lacks the receiver and no new values were read. These optional words are outside the 52-byte comparison.

## Not verified

No local incident dump, actual flag values, focus transition, lifetime change, runtime table selection or evidence of a reallocated queue. No observation of the branch results in the table. No launch, new capture, configuration change or patch.

## Assumptions

The checks assume the recorded frame, candidate tables, intact locals and stable global storage. Same-address reuse and replacement before the hunt getter remain possible even with a match. A mismatch could also reflect another writer or timing. Keep the [existing Phase 1 comparison](../../PHASE-1.md) unchanged. For the origin of the extreme points the [binding and third corner](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve) remain the more direct test.
