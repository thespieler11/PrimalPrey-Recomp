# Stability proposals for main

## Verified

The current Play-Test launcher checks the same incident hashes for A and B. The [bisect](../../Docs/stability/BISECT_PLAN.md) keeps that first pair intact. All proposed config deltas and pre-launch hashes reside in [staged/stability](../../staged/stability/README.md).

### Mac static analysis input

The [historical inventory](../../STABILITY-PLAN.md) and [baseline](../../baseline.py) pin the build. For a later private handoff, copy only `H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe` from EVE to `~/Projects/PP-lanes/stability/Primal Prey/PrimalPrey.exe` on the Mac. The destination is ignored by Git. Keep it out of commits and bundles. No Lab, dump, archive, DLLs, saves or installation tree are requested.

Expected length is 2,240,597 bytes and SHA-256 is `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`.

## Not verified

The matching image has not been located on the Mac. An image alone cannot establish heap contents or runtime dispatch.

No setting variant has launcher support verified in this checkout. No gameplay outcome or fix has been demonstrated.

## Assumptions

If Phase 1 yields a repeatable December signature and Clint approves a comparison, the lead could add a separate, explicitly named disposable trial choice while retaining the pinned A/B defaults. Record card, route, duration and expected config hash independently. Validate the whole inventory before launch and report rewrites. Never overwrite the incident sources or relax the control check. No change to PHASE-1 or the focus audit is proposed for the initial pair.
