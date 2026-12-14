# Q2 shadow Play-Test · held for Home Lab AI

## Verified

[Q2](shadow-q2.ini) is a separate comparison against G1. The [offline builder](shadow_quality.py) regenerates G1 from the pinned incident, verifies it and changes only gfx_shadowquality from 1 to 2. The wrapper stays byte-identical. Q2 has no launcher entry. G0–G5, Phase 1 and the installed copy remain unchanged.

| File | Expected Q2 SHA-256 |
|---|---|
| config.cfg | `4AA20E75CCAD749672F5B96C4EAEC93FF1CABE0595E4FA2293EB1FAD1FE89055` |
| dgVoodoo.conf | `324522DE38DEC1E3CBD0ED6F0D5401884096A509CB6434E4A52D0019E85E2EE8` |

## Not verified

[The sampling model](../../Docs/graphics/SHADOW_QUALITY.md) predicts more intermediate work and finer possible coverage. No runtime visual result or performance improvement is established.

## Assumptions

### Apply only by Home Lab AI after Clint approves this pair

1. Clear G0 versus G1 first. Keep Q2 outside the six-profile registry. Use a separate explicit Graphics route with independently pinned hashes. Never point it at the installation, Lab or a previous trial.
2. Follow the [fresh restore and inventory checks](README.md) for each run. For G1 use profiles.render with the G1 ID and pinned incident inputs. For Q2 pass the same three incident byte strings to `shadow_quality.q2(inputs)`. It returns both final files. Do not supply a previous trial or stack other overrides.
3. Write only the reviewed changed files in the fresh disposable trial. Confirm the full inventory, both output hashes, incident trophy hash and label before launch. Stop on drift. Only Clint starts an approved Play-Test.

### Clint’s comparison

- [ ] Follow the [90-second graphics card](PLAY_TEST.md) with G1 first, then Q2. Stop if either entry is unavailable. Keep settings and capture method identical.
- [ ] Record in-game time and weather if visible. Match weather, light direction and camera distance. The [offline model](../../Docs/graphics/SHADOW_LIGHT.md) predicts a stable fill from 08:39 through 16:21 on all modeled days. Prefer comparable views there when available. Keep all settings fixed. If light or weather differs, mark shadow density inconclusive.
- [ ] In a bright matched view, compare the same actor against sunlit terrain at the same apparent size. Match facing relative to the light and ground slope. A [quarter turn](../../Docs/graphics/SHADOW_PROJECTION.md) changes the available shadow values in the offline model. Inspect foot contact, moving limb edges and shadow density. If no comparable actor appears, report the pair as inconclusive.
- [ ] During movement, check for crawling edges, a detached or missing shadow, rectangular borders, flicker, lag behind motion and abrupt changes with distance. Reject any regression.
- [ ] Compare hitches and frame pacing during active shadows, including multiple actors if the same situation occurs in both runs. Retain existing approved timing records. Mark unmeasured timing as unknown.
- [ ] Record run IDs, matched conditions, config rewrites and exit outcome under Verified, Not verified and Assumptions. Require repeatable improvement with no lost detail or pacing regression before promotion.

### Rollback

Withdraw the Q2 route and preserve both trials. Recreate G1 from a fresh pinned restore for the comparison reference or G0 for the unmodified incident baseline. Verify the full inventory again. No in-place edits or deletion.
