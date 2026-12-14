# Mac stability · December clipping fault

## Verified

- Started from clean `mac/stability` at `6aa39d8`. Read LANES, the stability status, proposals, ENGINE handoff, triage, plan, backup, Phase 1, incident checker and producer notes. Read the referenced ENGINE findings at `fdb0c83` through Git.
- No matching game EXE found in the worktree, reachable Git objects by name or recorded size, Spotlight, or the accessible local paths searched. The worktree has no Lab. The lane's Python 3.9.6 imports pefile 2024.8.26 and Capstone 5.0.7.
- [Replayed the documented pairs](../../Docs/stability/CLIP_REPLAY.md). Only the first Y addition wraps. The final Y after 32 steps is `C1A00E99`. Widening the sum leaves the X decisions unchanged. After correcting negative wrap in the new checker, 10,000 seeded synthetic crossings matched a separate ctypes calculation.
- Prepared the [EXE-only checker and review plan](../../Docs/stability/CLIP_IMAGE.md). Missing and wrong-length inputs exited 1. All 14 tests passed, including synthetic PE mapping, operand and flag checks.
- Partitioned nonnegative limits under the documented predicate. Edge two reaches upper through 2,134,287,104. Equality with an odd setter limit is impossible. The recorded ZF alone cannot establish the actual limit.

### Turn 2

- Resumed clean at `2f3ba44` on `mac/stability`. No inbox or manager note here. A fresh Spotlight query, reachable Git name/size check and local Data volume search found no matching EXE. The filesystem search emitted 286 diagnostics, so coverage is incomplete. The ignored default path still fails the image check before parsing.
- Added [branch-aware ZF review](../../Docs/stability/CLIP_IMAGE.md#zero-flag-cross-check) to `clip_image.py --trace`. All 22 tests passed, including eight synthetic flag tests. Paths that exit the helper by RET end there. Unsupported paths are reported as incomplete.

## Not verified

The actual last ZF writer is unknown. Some filesystem paths were inaccessible. BOARD.md and PROTOCOL.md under AGENT_COMMS, root AGENTS.md and the stability inbox are absent here. No local check of original instructions, dump or heap. No game launch, patch or gameplay evidence.

## Assumptions

Next mission after the [single-file handoff](stability-proposals.md) is to run `clip_image.py --trace`, verify the last ZF writer, endpoint ordering and the second upper read, then compare projection stores, face indices and the gather. Keep the EXE private. No settings or gameplay changes are proposed.
