# Graphics proposals for Home Lab AI

## Verified

At `612a487`, TRIAGE.md and LANES.md already correct the old label. STABILITY-PLAN.md mentions a future comparison. PHASE-1.md and Play-Test.cmd describe the incident A/B request correctly. No historical path needs rewriting.

The old **“windowed” profile is fullscreen by configuration**. Its current name is `legacy-fullscreen-request`. Its config.cfg, dgVoodoo.conf and trophies.txt each match the incident snapshot by SHA-256. The launcher's separate `incident-fullscreen-request` label is intentional. The old mixed request had conflicting flags.

## Not verified

Neither the profile name nor monitor coverage proves exclusive fullscreen. None of the old trials establishes a borderless control. The existing A/B launcher has no graphics selector and enforces identical initial files.

## Assumptions

After G1 clearance and separate approval, consider the [held Q2 comparison](../../staged/graphics/SHADOW_Q2.md) for a future Graphics route. Independently pin both final hashes. Call `shadow_quality.q2(inputs)` on fresh verified incident inputs only. The installed config has different actor shadow and land distance settings. Keep Q2 out of Phase 1 and the G0–G5 registry.

Proposed shared wording for the lead and stability owner, for any future reference to the old trial or a clarification under PHASE-1.md **Verified**:

> The profile formerly labeled “windowed” is `legacy-fullscreen-request`. Both the game (`gfx_fullscreen 1`) and dgVoodoo (`FullScreenMode = true`, `AppControlledScreenMode = true`) request fullscreen. A and B use `incident-fullscreen-request` with the same settings. Actual presentation remains unverified.

Keep the Phase 1 schedule unchanged. After Clint approves a graphics trial, add a separate **Graphics** choice to Play-Test.cmd with a distinct route and profile label. Keep A/B pins, logic and reporting intact. Use the [staged contract](../../staged/graphics/README.md) only on fresh disposable incident copies. Pin the expected output hashes independently in the launcher, record the actual before/after inventory, module paths, window evidence and any rewrite, and exclude these runs from the A/B results. Reject unknown IDs and hash drift before launching. Only Clint starts a run.
