# December edge helper · static review of build 1.0.0.1

## Verified

The manager supplied `~/Projects/PP-bin/PrimalPrey.exe` outside Git. The file has 2,240,597 bytes and SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`. [The checker](clip_image.py) matched the PE32 x86 header, timestamp, preferred base, image size, 55 direct calls and 45 candidate virtual slots. Capstone and [Ghidra headless](ghidra/ClipReview.java) agreed on all 145 instruction starts in `00528CB0–00528E62`. The six mnemonic differences were JE/JZ and JNE/JNZ synonyms. I checked the addressing and flag operations in Ghidra P-code. Addresses are preferred VAs in hex.

### Why 608 becomes an address

[The December frame](../../TRIAGE.md) supplies the stack and register values. The following instructions are from the local image.

1. At `00529A00` EDI starts at zero. At `00529A6E–74` EDI advances by one and the byte offset by twelve. The fill frame reserves 5C bytes and saves EBX, ESI, EDI at `0052945A–5F`. Saved EDI is therefore at frame −68, or `001AF794`. The documented offset 1C80 divided by 12 gives 608.
2. `00528EF1/F5` forms two slot addresses. The pushes and stores through `00528F08` pass the addresses of the slots for points two and three. The helper compares signed X at `00528CD1`. When X₂ ≥ X₃, it stores 1 at ESP+18, puts the right slot in EBP and keeps the left slot in ECX. This matches the reported ordering bit.
3. The lower path loads a point pointer from EBP at `00528D14`, then its Y at `00528D21`. The other Y follows the same pattern at `00528D3C/44`. `00528D92` replaces the low slot's contents with the scratch pointer. Its slot address stays in EBP.
4. The upper path takes X through the pointer at `00528DB0/BA`. For Y, `00528DC2` instead loads EDX from **old EBP + 4**. That is `001AF790 + 4 = 001AF794`. The saved word is `00000260`. `00528DC5` replaces EBP with `00792D48` and preserves EDX. `00528DCA` reads through EDX with no displacement. This accounts for the reported read address. [The replay](CLIP_REPLAY.md) tracks the two address calculations separately.
5. The later pair at `00528DDC/DF` also loads a neighbor, this time via ECX + 4. On this ordering that would select the right slot and fetch the clipped low X (zero) as the other Y if the same state persisted. **Execution stopped earlier.** The equality test at `00528DE7` follows both reads. Equality at the upper limit would still enter the copy sequence.

The vertical helper called from `005291C8` provides a useful independent comparison. Its upper copies at `005290ED/F4` and `00529105/07` follow each slot to a point before adding four. That agrees with the lower horizontal copy and the two-word point layout.

### Zero flag cross-check

At `00528DA8/AA`, signed high X below the limit exits the clip. Every local path from the lower slot update to the fault passes **`00528DB3 XOR EBX, EBX`**. This forces EBX = 0 and ZF = 1. Only MOV instructions follow through the read. Both values match the recorded context. **The saved ZF tells us nothing about equality to the upper limit.**

[The path checker](clip_flags.py) tracks PC, possible ZF and last writer. It follows direct branches, treats RET as the end of this invocation and stops before the fault. Self-XOR sets ZF. Other supported writes allow both bits. JE and JNE select one successor per bit. With ZF set, JG and JA fall through and JLE and JBE jump. Other conditions remain unconstrained. Unsupported operations and unknown targets report gaps. In trace mode a gap or no ZF=1 path produces a nonzero exit. This build produced no gap and just one writer.

### Lower boundary correction

`00528D06/08` skips lower clipping only for **strictly positive** low X. The earlier Mac model missed equality. With low X = 0 and high X > 0, midpoint work still occurs and can change Y. With high X = 0, `00528D52/54` goes straight to the slot update. The earlier 32-step crossing and the count of ordinary pairs reaching upper are unchanged.

## Not verified

The Mac has no December dump or live heap. All runtime values come from the existing notes. No branch execution, setting, focus transition, upstream write or fix was observed. Ghidra's native mac_arm_64 decompiler was unavailable. The independent check used Ghidra's decoder and P-code without native decompilation.

## Assumptions

The address reconstruction assumes the recorded frame layout and unmodified preferred image. Reproduce locally from the worktree root with the private EXE. The scripts only read it. Keep logs and the temporary Ghidra project outside Git.

```sh
~/.local/re-venv/bin/python -B -m unittest discover -s Docs/stability -p 'test_clip*.py' -v
~/.local/re-venv/bin/python -B Docs/stability/clip_image.py --trace
review=$(mktemp -d)
~/.local/bin/ghidra-headless "$review" ClipChain \
  -import "$HOME/Projects/PP-bin/PrimalPrey.exe" -readOnly -noanalysis -max-cpu 2 \
  -scriptPath "$(pwd -P)/Docs/stability/ghidra" -postScript ClipReview.java
```

The Python checker accepts another path as a positional argument. Verify the Ghidra completion line for 145 Edge instructions and the discarded read-only import. The [previous face check](DECEMBER_CAUSE.md#what-can-the-original-minidump-still-answer) adds Polygon (127), Vertical (96), Gather (98), Points and Faces (5 each), Width and Height (9 each). The [record](CHILD_PROJECTION.md) and [settings](SHADOW_QUEUE.md) checks also print completion lines for 13 constructor, 156 queue, 52 key, 53 packet, 48 receiver, 264 root, 91 fill and 104 scan instructions. The [model loader review](MODEL_REMAP.md) adds eleven blocks from Load through EmitFaces, with 1,400 instructions. The [quality comparison](SHADOW_QUEUE.md#why-another-shadow-quality-can-change-the-fault-address) adds eight blocks from Quality through QuadSave with 317 instructions. The [math initialization and projection review](PROJECTION_PRECISION.md) adds six blocks from FirstUse through Project with 264 Ghidra instructions. The [matrix stack review](PROJECTION_STACK.md) adds another six blocks and 672 starts. The [group ordering check](MODEL_REMAP.md#how-much-of-the-model-can-contain-face-608) adds four blocks with 205 starts. The [exception residue check](PROJECTION_STACK.md#a-second-check-in-the-exception-context) adds six blocks with 299 starts. The [queue extent check](CHILD_PROJECTION.md#can-the-original-stack-bound-every-possible-child) adds 311 Resolve instructions. The [global scratch review](DECEMBER_CAUSE.md#did-an-earlier-upper-clip-finish) adds 53 VerticalFinish instructions. The [span review](CLIP_REPLAY.md#where-would-the-triangle-go-with-both-lookups-corrected) adds 119 ScanEdge instructions. The [display recovery review](DISPLAY_RECOVERY.md) adds 1,048 starts across 26 blocks. The [surface allocation check](SHADOW_QUEUE.md#could-an-exhausted-surface-pool-have-supplied-the-dimensions) adds 147 SurfaceInit instructions. The [binding review](DISPLAY_RECOVERY.md#can-the-gather-switch-arrays-during-the-face-loop) adds 359 starts across 12 blocks and checks all seven sets of field references in the executable sections. The [visibility check](MODEL_REMAP.md#can-the-selected-groups-coexist-in-one-frame) adds 268 FrameData, 154 FrameSelect and 58 ShellVisibility starts. The [independent X check](PROJECTION_STACK.md#recover-x-without-the-view-matrix) adds 138 starts across eight blocks from OffsetX through Scale. Checking the [SSE selections](PROJECTION_STACK.md#check-the-math-dispatch-first) adds another 71 starts in AxisMin, AxisMax, AxisTrig and AxisTrigAlt. The [receiver sample](PROJECTION_STACK.md#recover-x-from-a-receiver-point) adds 149 ReceiverAppend and 538 ReceiverCollect starts. A successful process exit alone can hide a script error.
