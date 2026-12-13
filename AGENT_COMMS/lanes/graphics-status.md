# Graphics lane log

## Verified

- 2026-12-13 · Started clean at `612a487` on `lane/graphics`. Read the five lane documents. Gaming check returned `NOT_GAMING`. Work is limited to lightweight offline checks and staging.
- Compared the legacy and incident game config, wrapper and trophy hashes. All three match. Both request fullscreen. The installed game config differs from the incident. Local DDraw.dll and D3DImm.dll report 4.7.1.3000 and match the manifest. Recorded the [shared wording and launcher proposal](graphics-proposals.md).
- 2026-12-13 · Staged [G0–G5](../../staged/graphics/README.md) and the [Play-Test card](../../staged/graphics/PLAY_TEST.md). Independent byte substitutions matched all six generated hash pairs. Changed lines versus incident were 0, 1, 6, 2, 2 and 2 respectively. In-memory negative checks rejected drift in each input, an unknown ID and an unexpected VSync edit.
- Read-only STX metadata scan found 307 of 307 layouts consistent through the last mip boundary. 72 have regions. No textures decoded or exported. No application, launch, heavy job or change to shared inputs.
- 2026-12-13 · Completed the [remaster plan](../../Docs/graphics/REMASTER_PLAN.md). Five offline tests passed, including synthetic STX cases with invalid offsets, an invalid sentinel, trailing bytes and truncation. Checked the 4:3 FOV identity, both example viewport fits and local document links.

## Not verified

No runtime presentation, graphics quality, stability, timing or crash fix is established.

## Assumptions

Phase 1 remains first. Only the lead integrates changes after Clint approves. Only Clint runs Play-Test. Next task after clearance is to enable G0 versus G1 as a separate graphics comparison and review paired evidence before trying G2–G5.
