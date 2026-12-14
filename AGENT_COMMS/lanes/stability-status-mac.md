# Mac stability · December clipping fault

## Verified

- Started from clean `mac/stability` at `6aa39d8`. Read LANES, the stability status, proposals, ENGINE handoff, triage, plan, backup, Phase 1, incident checker and producer notes. Read the referenced ENGINE findings at `fdb0c83` through Git.
- No matching game EXE found in the worktree, reachable Git objects by name or recorded size, Spotlight, or the accessible local paths searched. The worktree has no Lab. The lane's Python 3.9.6 imports pefile 2024.8.26 and Capstone 5.0.7.
- [Replayed the documented pairs](../../Docs/stability/CLIP_REPLAY.md). Only the first Y addition wraps. The final Y after 32 steps is `C1A00E99`. Widening the sum leaves the X decisions unchanged. After correcting negative wrap in the new checker, 10,000 seeded synthetic crossings matched a separate ctypes calculation.
- Prepared the [EXE-only checker and review plan](../../Docs/stability/CLIP_IMAGE.md). Missing and wrong-length inputs exited 1. All 14 tests passed, including synthetic PE mapping, operand and flag checks.
- Partitioned nonnegative limits under the documented predicate. Edge two reaches upper through 2,134,287,104. Equality with an odd setter limit is impossible. The recorded ZF alone cannot establish the actual limit.

### Turn 2

- Resumed clean at `2f3ba44` on `mac/stability`. No inbox or manager note at intake. A fresh Spotlight query, reachable Git name/size check and local Data volume search found no matching EXE. The filesystem search emitted 286 diagnostics, so coverage is incomplete. The original ignored default path failed the image check before parsing.
- Added [branch-aware ZF review](../../Docs/stability/CLIP_IMAGE.md#zero-flag-cross-check) to `clip_image.py --trace`. All 22 tests passed, including eight synthetic flag tests. Paths that exit the helper by RET end there. Unsupported paths are reported as incomplete.
- The 18:01 manager inbox subsequently supplied `~/Projects/PP-bin/PrimalPrey.exe`. Verified the full SHA-256, header, direct calls and slots. [Capstone and Ghidra](../../Docs/stability/CLIP_IMAGE.md) agree on 145 instruction starts. Both upper operands select adjacent slots. The later one is beyond the reported crash. Self-XOR at `00528DB3` explains ZF=1 and EBX=0 independently of the limit. Corrected lower equality in the replay. All 25 tests passed including the private build.
- [Traced child IDs and dimensions](../../Docs/stability/CHILD_PROJECTION.md). The resolver can emit zero for the first record. Count and prepass skip zero. Emission skips −1. The parent sets the limits and recursive projection reloads each child's own dimensions. Confirmed 13 slots, scale and clamp constants and the imported conversion. All 29 tests passed. No ordinary child size explains the six words. A fitted arithmetic example matches all six under one hypothetical conversion model.
- [Checked all three edge calls](../../Docs/stability/CLIP_REPLAY.md#edge-order-rules-out-equality-without-relying-on-the-setter) and the rotating scratch addresses. With stable state, equality at X₂ would fault a call earlier. The observed edge requires U < X₂ even without the odd-limit formula. All 32 tests passed, including 2,058 boundary cases for edge order.
- [Bounded the gather](../../Docs/stability/VERTEX_PRODUCER.md#mac-follow-up-on-the-three-gather-addresses) with the recorded candidate bases. Signed local indices plus a cursor in [0,372] cannot reach the face allocation. For each pair, all 2,983 overlapping byte offsets exclude a match of two or more bytes inside an intact ordinary array. Under the documented stride and unchanged copies, an index-only explanation needs three distinct out-of-range indices. All 35 tests passed.

### Turn 3

- Resumed at `0710bf0` on `mac/stability`. The untracked manager inbox identifies the private EXE. Rechecked its full digest. [Record lifetime](../../Docs/stability/CHILD_PROJECTION.md#what-writes-the-dimensions-before-recursion) shows two allocation sequences, a counter reset and an append path. Constructor and append writes cover 40 and 122 record bytes respectively, leaving both child dimensions untouched. Capstone and Ghidra agreed on 145 helper, 13 constructor and 156 queue instruction starts. The read-only import was discarded. All 38 tests passed.
- [Mapped the shadow keys](../../Docs/stability/SHADOW_QUEUE.md) through the mode 2 packet. On the reviewed path, unchanged incident values admit type 0 through the setting checks. S1 would close both type gates. Two intervening dispatches can receive the packet. Capstone and Ghidra agreed on another 140 instruction starts. All 39 tests passed.
- [Checked the earlier face constraint](../../Docs/stability/CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces). Under stable inputs and unreadable low addresses, faces 0–607 cannot connect the third point of 608 to either of its first two, even indirectly. Tested both outcomes on synthetic prefixes. All 43 tests passed including 1,225 topology comparisons. No incident prefix is available.
- [Extended the existing offline reader](../../Docs/stability/VERTEX_PRODUCER.md#additional-checks-for-the-existing-december-dump) to cross-check the root ordinal, candidate array base, surface class and stale child-list position. Excluded two reused slots. Verified the six-pair output bound before the stale saves. All 48 tests passed. Capstone and Ghidra agreed on 459 more instruction starts. These stack predictions have not been tested on the EVE dump.
- [Inverted the projection](../../Docs/stability/CHILD_PROJECTION.md#how-large-would-the-dimensions-have-to-be) under exact products with an X spill and under 24-bit arithmetic. For one record to account for all three pairs, both signed dimensions must be extreme. Negative Y cannot fit the 24-bit model. All 51 tests passed including independent forward checks and 428 binary searches.
- [Checked parent and child order](../../Docs/stability/SHADOW_QUEUE.md#when-can-the-resolver-choose-child-id-zero) over 3,373 decoded instructions. A fresh child appended after its queued parent cannot resolve to zero under stable first-match lookup. An earlier matching key still can. The 372/372 count also weighs against an emission-only subtree containing any positive vertex count.

## Not verified

Ghidra native ARM decompilation was unavailable. The independent decoder and P-code check succeeded. No local dump or heap. No new incident slot values or face prefix were available. Effective settings, actual child dimensions, conversion results and face indices remain unknown. The fitted example supplies no runtime evidence. No game launch, patch or gameplay evidence.

## Assumptions

The stack values are from the recorded December frame. Compare the emitting record’s dimensions and vertex range with the three face indices when available. Keep the EXE private. No settings or gameplay changes are proposed.
