# Static review of PrimalPrey.exe 1.0.0.1 on Mac

## Verified

The Mac has Python 3.9.6, pefile 2024.8.26 and Capstone 5.0.7 in the reverse engineering environment. The [checker](clip_image.py) opens a single file for reading. It checks size and SHA-256 before parsing, then checks the x86 PE32 header and maps preferred virtual addresses through the section table. It never loads the program into a process as executable code.

The missing-file and wrong-length runs returned 1. [Unit tests](test_clip_image.py) also exercise a wrong hash, an artificial in-memory header with different raw and virtual offsets, unmapped spans, a relative call, and synthetic x86 operands. These fixtures contain no recovered instruction listing. The [flag tests](test_clip_flags.py) use invented instruction sequences to check branching, loops, an early return, an incoming flag, a jump back from beyond the stop address and incomplete paths. The [arithmetic replay](CLIP_REPLAY.md) works without the image.

## Not verified

No matching image was located here. The positive check against the game and the review below remain pending. The labels, disassembly starts and expected values come from [triage](../../TRIAGE.md), [the producer notes](VERTEX_PRODUCER.md) and [incident.py](../../incident.py). A file check cannot recover live stack or heap words, confirm a particular shadow setting, establish an Alt-Tab trigger or validate a fix.

## Assumptions

### Input and commands for the next Mac pass

The [handoff](../../AGENT_COMMS/lanes/stability-proposals.md) needs only `H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe` from EVE. The default local path is `~/Projects/PP-lanes/stability/Primal Prey/PrimalPrey.exe`. Keep the original private and outside Git. No Lab files are needed. From the worktree root run

```sh
~/.local/re-venv/bin/python -B -m unittest discover -s Docs/stability -p 'test_clip*.py' -v
~/.local/re-venv/bin/python -B Docs/stability/clip_image.py
~/.local/re-venv/bin/python -B Docs/stability/clip_image.py --trace
```

A different local location can be passed as a quoted path argument. Keep listings local. A mismatch calls for review of the input or the published interpretation. Keep the build pin unchanged. After successful header validation, `--trace` prints linear windows before checking the operands, so an unexpected operand can still be inspected. A window can end between instructions. Check reported undecoded tails and branch targets before inferring control flow. The exit code covers the explicit checks only.

### Checks and decisions

| Step | Machine check | Manual review |
| --- | --- | --- |
| 1. Edge | Decode from `00528CB0` to the fault. Check the `[EBP+4]` load into EDX at `00528DC2`, intervening EBP write preserving EDX and `8B 12` at `00528DCA`. | Trace old EBP to the endpoint slot. Verify scratch reassignment, the lower second-component path at `00528D14/21`, slot update at `00528D92` and both upper reads through `00528DDC/DF`. Separate the later read from the fault. |
| 2. Frame | Resolve calls at `00528F08`, `0052946E` and `00529A60` to the documented helpers. | Count saves and pushes, recover both LEAs before the second edge, locate the EDI save in the fill frame and check the 12-byte record advance. Compare with the [slot calculation](CLIP_REPLAY.md). |
| 3. Projection | Check the two calls at `005126B3/C4` to `0059B058` and ten candidate table entries. | Trace clamp order, dimension operands, scaling, conversion result stores and widths. Check for any intervening write between the integer outputs and the caller's local copies. Record which conclusions depend on dynamic values. |
| 4. Counts and gather | The listing includes count and emission windows and the triangle loop. | Compare child conditions at `00512524/43` and `0051286B`, signed index loads, cursor additions, and point and face strides. Distinguish static checks from the unknown record at `0EB76CA0`. |

### Zero flag cross-check

The linear listing marks possible ZF writers. After the operand checks, [the path check](clip_flags.py) starts at the published slot update at `00528D92` and stops **before** `00528DCA`. It follows direct branches within the decoded helper, including jumps beyond the fault address. A return ends that invocation. Each state records the address, the latest writer and one possible value of ZF. Both incoming bits are possible. Each supported integer write allows either result. JE and JNE select one successor per bit. With ZF set, JG and JA fall through and JLE and JBE jump. Other flag conditions remain unconstrained.

Read the list for **ZF=1** against the saved flags. A writer listed only for ZF=0 cannot explain the saved bit on a covered path. An incoming flag requires tracing earlier than the slot update. A call, indirect branch, undecoded target or unsupported instruction leaves a gap. In trace mode any such gap or an empty ZF=1 list produces a nonzero exit after printing the evidence. Resolve gaps before excluding a writer. Even a single candidate needs a manual operand and path check because this analysis permits impossible combinations of register values and other flags.

Compare the candidate operands with the [limit partition](CLIP_REPLAY.md). If a later instruction sets ZF, the saved bit does not constrain the earlier comparison. If an unchanged direct X₂ versus U comparison supplied ZF, recheck the assumed setter and endpoint data.

If the operands and frame agree, retain the saved-ordinal explanation and prioritize the first point where the producer and gather contracts can diverge. Report discrepancies by VA in the Mac status. No binary modification, gameplay, or changes to the existing Phase 1 comparisons are part of this review.
