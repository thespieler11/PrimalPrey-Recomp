# Stability proposals for main

## Verified

The current Play-Test launcher checks the same incident hashes for A and B. The [bisect](../../Docs/stability/BISECT_PLAN.md) keeps that first pair intact. All proposed config deltas and pre-launch hashes reside in [staged/stability](../../staged/stability/README.md).

## Not verified

No setting variant has launcher support verified in this checkout. No gameplay outcome or fix has been demonstrated.

## Assumptions

If Phase 1 yields a repeatable December signature and Clint approves a comparison, the lead could add a separate, explicitly named disposable trial choice while retaining the pinned A/B defaults. Record card, route, duration and expected config hash independently. Validate the whole inventory before launch and report rewrites. Never overwrite the incident sources or relax the control check. No change to PHASE-1 or the focus audit is proposed for the initial pair.
