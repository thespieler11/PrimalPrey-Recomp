# Mac stability · December clipping fault

## Verified

- Started from clean `mac/stability` at `6aa39d8`. Read LANES, the stability status, proposals, ENGINE handoff, triage, plan, backup, Phase 1, incident checker and producer notes. Read the referenced ENGINE findings at `fdb0c83` through Git.
- No matching game EXE found in the worktree, reachable Git objects by name or recorded size, Spotlight, or the accessible local paths searched. The worktree has no Lab. The lane's Python 3.9.6 imports pefile 2024.8.26 and Capstone 5.0.7.
- Recomputed the lower clip from the documented pairs. The first Y addition wraps. The final Y after 32 steps is `C1A00E99`.

## Not verified

Some filesystem paths were inaccessible. BOARD.md and PROTOCOL.md under AGENT_COMMS, root AGENTS.md and the stability inbox are absent here. No local check of original instructions, dump or heap. No game launch, patch or gameplay evidence.

## Assumptions

Next work is a repeatable arithmetic check and a read-only EXE check. The [single-file request](stability-proposals.md) is for a later private transfer by the lead. Only the second check needs it.
