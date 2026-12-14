# Which shadow setting reaches the December pass?

## Verified

**The actor setting maps to type 0 at the queue gate.** The static setting maps to type 1. With mode 2, the saved incident values and unchanged forwarding, only type 0 passes the setting checks. With both values zero, this append path admits neither type. This narrows what [S1](BISECT_PLAN.md) tests. It does not identify the crashing actor or establish the live settings.

### From key to receiver

These are preferred hex addresses and offsets in the [pinned image](CLIP_IMAGE.md). Run `clip_image.py --trace` as described there. [The checker](clip_records.py) reads each NUL-terminated key through its pointer, checks the field address and joins the two sets of dword copies. Capstone and Ghidra agreed on 52 key-block, 53 export and 48 receiver instruction starts.

| Key | Pointer cell | Settings field | Mode 2 packet | Receiver | Test in queue |
| --- | --- | --- | --- | --- | --- |
| gfx_shadowactors | 0060004C | +98 | +74 | +4288 | 00502DEE, type 0 |
| gfx_shadowstatics | 00600050 | +9C | +70 | +4284 | 00502DDC, type 1 |
| gfx_shadowtree | 00600048 | +A0 | +78 | +428C | No test in this gate |

1. At `0052606F–90`, the outer object installs table 005C5598 and stores the result of the constructor at 00524260 in +8 on successful allocation. The member uses table 005C555C. Its +04 method pairs the key and field address at `0052485C–BA`. Slot +20 → 00524060 compares the name through 005739B0 (KERNEL32 lstrcmpiA). On equality it stores the MSVCRT atoi result through the fourth argument at 00524089. The adjacent +2C method formats a value in the opposite direction.
2. `0047BA6A–85` passes 2 and the function's first argument to slot +14. The matching outer method 005263B0 forwards both to member +8's slot +14 → 00525F60. For mode 2 the copies at `00525FF3–0052600B` give the packet offsets above. The outer method can subsequently dispatch to a second member at +10 with the same arguments.
3. `0047BA91–A3` also passes the packet to another receiver's +18. Then `0047BAC7–CE` forwards the same first argument to 0047AC71. At `0047AE38–48`, the arguments to +28 are 2, packet, 0. Table 005C4AE4 maps +28 to 004DC300. Mode 2 sets receiver +10 to 2. Case zero in table 004DC818 selects 004DC347. The stores at `004DC3F8–004DC40D` give the receiver fields. These are static table matches. Both intervening dispatches matter when checking for overrides.

### Why another shadow quality can change the fault address

All three renderers reach the **same** horizontal helper. The [saved settings](SETTINGS.md) have `gfx_shadowquality` = 1 in both profiles. This predicts the 2× table and both direct returns in the incident. It adds an independent explanation for the selected caller. It does not explain the extreme points.

The key at pointer cell 00600054 is paired with settings +A4 at 005248CB–DF. The compare and parse method writes a dword. At 0052600E/15 the mode 2 exporter forwards only the low word to packet +68. At 004DC413/17 the parser copies that word to +427C. The selection at 004DC492–547 constructs the renderer stored at parser +472A0. The names below come from the PE type descriptors reached via each table's preceding dword. Addresses and displacements are hex.

| Selector | Constructor → table | Class | Gather → fill | Fill return from polygon / gather return from fill | Word beside the right slot |
| --- | --- | --- | --- | --- | --- |
| 0 or fallback | 00528A80 → 005C5674 | CTexRen | 005296D3 → 00529310 | 0052932C / 0052981A | 12 × i + 8 |
| 1 | 00528AD0 → 005C56A4 | CTex2XAARen | 00529933 → 00529457 | 00529473 / 00529A65 | i |
| 2 | 00528BC0 → 005C56D4 | CTex4XAARen | 00529B53 → 00529595 | 005295B1 / 00529C86 | X of point two |

Each fill reserves 5C bytes and saves EBX, ESI, EDI before calling 00528E70. Hence the neighbor is always **saved EDI** at fault ESP+40 for these calls. The caller determines its meaning. The base gather sets EDI to 8 at 005297B5, uses offsets −8, −4 and 0 to address the face, and adds 12 decimal at 00529824. For i = 608 this predicts 00001C88. The 2× gather [counts in EDI](CLIP_IMAGE.md). The 4× gather counts in **ESI** and keeps its offset at loop frame −8. At 00529C58/5B it loads X₂ into EDI and stores it in the point copy. EDI remains unchanged through the call at 00529C81. Thus even an apparently large read address could have this origin. It could also be readable.

For an existing matching exception, check M(ESP+34) and M(ESP+AC) against the two return columns **before** interpreting EDX. On the 4× path use saved ESI at ESP+44 for i. On the base path use M(loop frame −4). Read the loop frame from ESP+A8. The [December offsets and 52-byte decision](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve) are specific to the 2× frame. The scale getters and limits also vary with the renderer, so no alternate outcome follows from replaying unchanged coordinates. A quality switch would leave the common defect in place. Keep the planned settings unchanged.

### From receiver to shadow pass

The path ending at the recorded return 0050A2F6 calls the [counter reset](CHILD_PROJECTION.md#what-writes-the-dimensions-before-recursion), then 00509AA0 and 004FD2C0 before 0050A660. The two intervening routines have conditional call sites at 00509D06 and 004FDDB2 targeting **00501660**. That routine puts the receiver in EBP, saves the submitted object pointer at ESP+30 and checks its flags, depth and type. Reaching the append is conditional.

- At `00502DCC–00502E20` the gate requires receiver +10 = 2. A nonzero +4284 with object word +5A = 1 goes to the common checks. Otherwise +4288 must be nonzero and +5A must equal zero. ESI is zero here. An alternate entry at 0050332B reloads the object and jumps to 00502DD2 after the clears at 00501E74 or 00501F94 on its incoming paths.
- A set bit 20 hex in the object's +0C byte or an existing count of at least 80 skips insertion. The object type is written at record +10. Type 2, though handled later by the shadow consumer, cannot pass this particular gate.
- The record receives the submitted object pointer as its +6C key, the signed word at object +5C as its +70 count and the array at object +64 as +74. These are the [resolver inputs](CHILD_PROJECTION.md). A switch can therefore affect the available children as well as the roots.

### When can the resolver choose child ID zero?

**A first-time child appended by the queued parent's own recursive call cannot be record zero.** This narrows the [difference between count and emission](CHILD_PROJECTION.md#three-consumers-of-the-list). The resolver can still return zero for an earlier matching key.

The [control-flow check](clip_records.py) examines 3,373 instructions from 00501660 up to 00504C05 on the object +58 = 0 arm. It follows both successors of conditional branches, lets calls return and stops at the other arm or the common exit. These are possible paths, without proving the branch predicates hold simultaneously.

1. The entry saves the object pointer at ESP+30. The unsigned depth test at 0050168D excludes depths above three. At 0050301B the append copies the pointer as the key and at 0050306D it advances the queue count.
2. The later child loop at 00503FB4 reads the same count and array fields (+5C, +64) used for the queued child requests. It selects a child at 00503FCC–D4. At 00504B9B–AD the code increments depth, writes the child pointer into the submitted structure and calls 00501660 again. Every local path to that call passes through 00503FD4 and 00504BA7. A parent can skip its own append and still reach the child loop. There is no local path from the call's return at 00504BB2 back to the parent append.
3. With stable array order and a monotonically increasing count, if both items append in this parent-then-child traversal and the child key first appears there, the resolved ID is strictly larger than the parent's. For example, two fresh records A then B with A requesting B resolve to ID 1. With an earlier B then A then another B, the first match is ID 0. A previously submitted B could also be selected even if its later append is skipped. The depth check limits this submission traversal. It does not independently bound recursion through the later resolved list.

For a finite traversal with unchanged nonnegative counts and no cursor wrap, an emission-only ID-zero **subtree** with even one positive vertex count anywhere would break the recorded 372/372 equality. The count traversal excludes the entire subtree at that link. Shared descendants reached on other paths do not cancel the extra visits. This makes a simple extra child less compelling than checking the dimensions and indices on a child visited by both passes.

### Could an exhausted surface pool have supplied the dimensions?

**No, assuming the reviewed scan and unchanged tables.** There is a separate boundary read when the pool fills. Neither outcome of that read can select a root or supply a fourth size to the December pass.

- At 004F765C–7C the two allocation requests are D20 bytes for parser +47298 and B4 for +4729C. These are different from the [80 queued records](CHILD_PROJECTION.md). Each surface entry is 3C bytes. The first pool holds 56 slots and the second holds three class descriptors. The initialization loop uses counts **8, 16, 32** from 005FCE30 and increments its byte offset by 3C at 004F784E. The thresholds at 005FCE40 are the cumulative **8, 24, 56**. Capstone and Ghidra agreed on 147 initializer instructions. I also checked the scan's comparison order in P-code.
- On the root path EDI starts at zero. At 0050AAE0 the code tests the status word at slot offset +10 against one. While occupied, 0050AAF3 checks the **old** index against 56, then 0050AAFC increments it and advances the address by 3C. At 0050AB08 it tests the **next** status before checking the new index against 56.
- If it advances from occupied slot 55, this tests a two-byte word at pool offset D30, outside the requested D20 bytes. A later eligible root with the cursor still at 56 also reaches the initial test before a bound check. I have no evidence that this occurred. If a read succeeded and returned one, the old-index check would take 0050ABEE. Any other value reaches the check at 0050AB12 and takes 0050ABF2. Both skip the selection and dimension stores.
- The only explicit EDI writes in 0050AA89–0050AC16 are the initial clear and the increment. Once exhausted, the scan cannot come back to a usable slot before its reset at 0050AC17. A call at **0050ABA3**, which the December return identifies, therefore precedes any such exhaustion in that scan. For every selectable index the class advances at 8 and 24 and cannot select class three. The stores at 0050AB53/60 supply the same ordinary size on both axes. [Child dimensions](CHILD_PROJECTION.md) remain independent.

**Proposal only.** Check capacity before the first status access and again after advancing, before the next read. Preserve the existing skip on exhaustion. This is separate from the [triangle mitigation](DECEMBER_CAUSE.md#mitigation-proposal-only) and would not prevent the reported read through 608. No code in the game was changed.

## Not verified

No evidence of surface exhaustion or the contents of neighboring storage. No live packet, receiver flags, object type, queue entry, model, settings rewrite or executed branch has been recovered. Other paths and callbacks could affect submission. No gameplay test, executable modification or visual change was made.

## Assumptions

The scan argument assumes EDI is preserved across calls, status changes follow the reviewed path and the size tables stay intact. The incident prediction assumes the candidate tables, unchanged values through forwarding, a zeroed count and this population path. A repeat with actor and static flags **verified zero at the gate** and the same call chain would challenge that explanation. Check other population paths, dispatch and timing before attributing it to the tree setting. A config file alone cannot establish the two receiver values. Keep the scheduled Phase 1 pair unchanged.
