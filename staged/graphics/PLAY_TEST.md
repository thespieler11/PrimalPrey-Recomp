# Clint’s graphics Play-Test card · hold for approval

## Verified

A and B both request fullscreen. They belong to [Phase 1](../../PHASE-1.md). **Only Phase 1 is scheduled.** The [graphics profiles](README.md) are staged separately.

The [terrain controls](../../Docs/graphics/GROUND_DETAIL.md) differ between the installed config and G0. G0 and G1 request the same texture detail, terrain blending and land mip settings. Use only the named pair for a ground comparison. The lead can check those settings from the trial files without changing any options.

## Not verified

The Graphics choice is proposed. A missing choice means stop. Never substitute A or B, launch an executable directly or alter an option to imitate a profile.

## Assumptions

### Before a pair

- [ ] Wait for Clint’s approval and confirmation from Home Lab AI that the named pair is enabled. Use **Play-Test.cmd → Graphics** in the lead's project folder. Only Clint launches.
- [ ] Keep monitor, desktop resolution, refresh, DPI scaling, driver settings, background load and capture method the same. Note them once. Start with the comparison ID in the table below. Record each run ID and check the displayed profile. Stop on a mismatch.
- [ ] Use **Styracosaurus Rodeo**. If unavailable, report the menu and stop. Look at menu text, the edges and pointer alignment. Leave all options unchanged. No planned focus switches.

### Each attempt · 90 seconds of gameplay

- [ ] Start timing when movement is available. Hold W straight ahead for 10 seconds, release and leave the view facing forward.
- [ ] At 30 seconds compare the same ground patch, distant trees, sky gradient and HUD edges. At 45 seconds check the specific item below. Use matched private frames only if capture is already approved and identical in both runs.
- [ ] At 60 seconds hold S for 10 seconds. Watch for shimmer, tearing, hitches and changes in movement speed. At 90 seconds exit the hunt and quit normally. Check for a clean return to desktop.
- [ ] Stop the pair on a crash, freeze, black screen, missing detail, clipped or stretched picture, input mismatch, sound loss or other regression. Report interruptions or route divergence. Never count menu time or retry a failure silently.

| Order | Check at 45 seconds and during motion |
|---|---|
| G0 → G1 | Proportions of round UI and letters, full top and bottom, equal side bars on wide displays. Reject blur, distortion or cropping. Clear G1 before later comparisons. |
| G1 → G2 | No frame or title bar, centered content, no exposed desktop or taskbar, correct pointer positions. Note any resize between menu and play. Screen coverage alone leaves presentation unverified. |
| G1 → G3 | Better fine geometry without soft text, seams, missing effects, displaced overlays or frame skips. |
| G1 → G4 | Smoother diagonal edges without foliage halos, transparent gaps or blurred HUD. |
| G1 → G5 | Clearer ground into the distance without crawling patterns, atlas seams or color fringes. |

Report each pair below. A clean first pair is a screening result. The lead can schedule the reverse order before considering promotion.

- **Verified** — IDs in order, run IDs, seconds in play, last action, visible differences, sound, exit outcome and any settings rewrite the lead observed.
- **Not verified** — missing evidence, interruptions, any uncertainty about mode, internal resolution or performance.
- **Assumptions** — whether scene, movement and display conditions matched. Include any difference.
