# Stability lane · 13 December 2026

## Verified

- Started on clean `lane/stability` at `612a487`. Read the five intake docs. Gaming check returned `NOT_GAMING`. Work is offline and read-only against the shared evidence.
- Located five archived WER reports. Four separate earlier sessions share one failure bucket. December's report links to the saved events by integrator ID.
- Compared the captured 256-byte instruction window to the archived image. Traced the saved index and the endpoint slots through the triangle loop using the x86 dump and MSVC DUMPBIN.
- Committed [triage](../../TRIAGE.md), the offline frame check and [settings ledger](../../Docs/stability/SETTINGS.md) in `c2fa85c`. The 32-step clip replay matches all three scratch pairs. Verified three inner direct returns and the four outer return slots against the archive, including three candidate virtual targets. Ten deliberately altered in-memory inputs were rejected by the frame check.
- Prepared [Play-Test cards](../../Docs/stability/BISECT_PLAN.md) and [staged deltas](../../staged/stability/README.md). Independently checked all 189 ledger rows, nine trial hashes by whole-line substitution, coverage of all ten deltas, report headings and local links. No variant files were written into Lab.
- Checked the run directory for a Phase 1 handoff. Only the 12 December legacy run was present. No new A/B run to classify yet.

## Not verified

No gameplay, focus audit, change to the game or Lab, or claimed fix. The trigger, origin of the extreme coordinates, live virtual targets and effective settings remain open. Trial hashes are pre-launch expectations only.

## Assumptions

Next task is to classify Clint's Phase 1 A result by run ID, matched fault and configuration drift. B follows only after a clean A. Main owns focus analysis. If the December fault repeats, seek Clint's approval through the lead for the first one-variable comparison. See the [launcher proposal](stability-proposals.md).
