# Shadow settings and the held Q2 comparison

## Verified

**The engine has a built-in 4×4 shadow sampling path.** The [Q2 delta](../../staged/graphics/shadow-q2.ini) changes one byte of G1 in memory. It keeps actor shadows enabled, preserves the wrapper exactly and requests that path. Both antialiased paths skip the resolve above 64 on either output axis. Keep the original slot dimensions.

### Settings and their destinations

The [offline audit](../../staged/graphics/shadow_quality.py) checks the pinned private image, the pinned incident inputs and all six existing profile hashes. It reads the installed settings separately. Offsets and preferred x86 addresses are hexadecimal. Settings are decimal.

| Setting | Installed at check | Incident and G0–G5 | Q2 | Graphics → setup → parser |
|---|---:|---:|---:|---|
| gfx_shadowactors | 0 | 1 | 1 | +98 → +74 → +4288 |
| gfx_shadowstatics | 0 | 0 | 0 | +9C → +70 → +4284 |
| gfx_shadowtree | 0 | 0 | 0 | +A0 → +78 → +428C |
| gfx_shadowquality | 1 | 1 | 2 | +A4 → +68 → +427C, low word |
| gfx_landpop | 8 | 18 | 18 | +2C → +04 → +4218 |

The installed config would confound both shadow and distance comparisons. Use a fresh incident restore for each member of a pair. No shared file changed.

- **Names and values.** SGraphicsData at table 005C555C uses strings via 00600048–00600054. The four name handlers at 0052485C–005248DF pass field addresses to +20. The helper at 00524060 compares names and calls the atoi import at 0052407C on a match. The reverse handlers at 00525210–005252C0 and save sequence at 00525B9F–00525C24 agree. The graphics constructor at 00524260 sets actors, statics and quality to one and tree to zero. The incident overrides statics.
- **Setup.** The owner constructs its configuration via 0047A00A, 00446E92 and 00526085. At 0047BA70–0047BA85 it passes mode two and the setup pointer to slot +14. SConfigData at 005263B0 forwards to SGraphicsData via +8. The mode-two copy at 00525F60 writes the settings at 00525FF3–00526015. An optional second handler can follow at 005263D2. The owner callback through +18 at 0047BAA3 resolves to an empty handler at 00480330 on the reviewed table. The [stage path](HUNT_SETUP.md) continues through 0047BACE and 0047AE48. Parser setup at 004DC3F8–004DC41D copies the four shadow fields.
- **Selection.** At 00502DD2–00502E35 the reviewed object producer uses +4284 for source kind one, +4288 for kind zero. Source byte +0C bit 0x20 can exclude either. The producer also requires parser +10 equal to two and room below 80 descriptors. Actor settings therefore map to kind zero on this route. The [saved timer thresholds](HUNT_RECEIVERS.md) were zero for kind zero and 100 for nonzero kinds. Do not infer a refresh every frame. A scan of literal +428C displacements found only the setup store. A tree rendering effect remains unresolved.
- **Distance.** The name pointer at 005FFFCC links gfx_landpop to graphics +2C at 00524504, then to setup +4 at 00525F81 and parser +4218 at 004DC36F. This fills the configuration gap in the [span model](HUNT_SETUP.md). Input 18 predicts span 22 and far 1267, consistent with the saved layout. Input 8 predicts span 20 and far 1151 or 1152 depending on intermediate precision. A saved far value alone cannot recover the input.

### What quality changes

The [lighting and row study](SHADOW_LIGHT.md) follows the fill and weight inputs to both renderers. It narrows the possible precision gain in the original three tiers and identifies time-of-day transitions to avoid in a matched comparison.

At 004DC492–004DC554 the selector constructs the renderer stored at +472A0. Unrecognized selector words follow the base constructor. Q2 accepts only the reviewed change from one to two.

| Selector | Constructor | RTTI name | Scale on each axis | Resolve at slot +28 |
|---|---|---|---:|---|
| 0 | 00528A80 | CTexRen | 1 | 005296D3 |
| 1 | 00528AD0 | CTex2XAARen | 2 | 00529933 |
| 2 | 00528BC0 | CTex4XAARen | 4 | 00529B53 |

The scale getters at +10 and +14 feed projected geometry at 0051266D and 00512696. Dimension setters +18 and +1C keep the output dimensions and scale the scratch axes. At 005129DB the output clear still uses two bytes per output texel. The guards at 0052993D–0052996B and 00529B5C–00529B8E return early above 64. Increasing texture request sizes could therefore leave cleared outputs without resolved silhouettes.

| Original [slot tier](HUNT_SHADOWS.md) | G1 sample grid | Q2 sample grid |
|---|---|---|
| 8 × 64² | 128² | 256² |
| 16 × 32² | 64² | 128² |
| 32 × 16² | 32² | 64² |

Each AA renderer has a reusable byte buffer. The allocation requests are 16,416 and 65,568 bytes including alignment allowance. Clearing each slot once would touch 229,376 and 917,504 intermediate bytes respectively. The unchanged output clear totals 114,688 bytes. These are hypothetical byte counts, independent of actual refresh frequency and frame time.

For interior texels, 00529AE3–00529B1C and 00529D1D–00529DAC average four or sixteen raster bytes with integer truncation. Both paths multiply by a row byte, shift right eight and index the same 256-entry word table built at 004DC568–004DC58A. For index i the word is `((255 − i) & 0xF0) << 8`. For synthetic binary samples and a row weight of 255, the model produces five distinct words at level one and sixteen at level two. Replicating each level-one sample four times preserved the lookup result for every binary block and every byte weight. The actual raster values and final blended colors still need observation.

### Reproduction

Check the graphics gaming lock before each Python command. Stop on GAMING. The script uses the standard library and existing lane modules. It constructs the candidate in memory and has no apply command.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$incident = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014'
python -B staged/graphics/shadow_quality.py $exe $incident
python -B staged/graphics/test_shadow_quality.py
```

## Not verified

Runtime settings overrides, actual renderer choice, tree shadows, visible edge improvements, frame pacing and stability remain open. No launch, capture, file deployment or quality promotion occurred.

## Assumptions

The settings copy follows the reviewed tables without a later override. Sample counts assume successful builds of all slots once. The binary example measures lookup precision only. Use the [held Play-Test card](../../staged/graphics/SHADOW_Q2.md) after approval and G1 clearance. Keep G1 if visual or timing evidence is inconclusive.
