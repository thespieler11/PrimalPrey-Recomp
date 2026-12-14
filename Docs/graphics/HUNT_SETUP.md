# Hunt grid scale and depth check

## Verified

**The lost-cell counts alone overstate the evidence for a visible regression.** In a level-camera model with the constructor defaults and saved camera parameters, none of the omitted cells touched the original clipped horizontal view. At 16:9, the old list also covered the entire wider slice in all 96 central test views. At 3440×1440, it missed a cell in one case. Preserve the reference list and test coverage separately.

### Map and camera inputs

The later [settings trace](SHADOW_QUALITY.md) connects gfx_landpop to setup +4. The pinned incident uses 18. That input and the constructor default of 25 both yield span 22.

These are preferred virtual addresses in the private build checked by [hunt_setup.py](../../staged/graphics/hunt_setup.py). The diagnostic checks the hash, dispatch targets and setup constants. The instruction trace is a manual reading.

- **Scale.** 004812C4 constructs a parser via 004DB710. At 004812EA–004812F8 the caller passes 16.0 from 005C2A18 to slot +B0. The table at 005C4AE4 resolves this to 00513920, which writes parser +A4. 004709AA publishes the pointer at owner +10. The getter at 00408DB0 reads that offset.
- **Map.** 00531710 handles SMAP data. For the three local SMAP 02 02 headers, offsets 6 and 10 hold the grid dimensions. The float at 14 is the step. The three floats beginning at 18 give the origin. These offsets are decimal. The stores at 0053185B–0053192D set map +98, +9C, +AC, +B4, +B8 and +BC. Parser setup 004F3975–004F3A95 takes dimensions from the map, multiplies step by parser +A4 for spacing +9C and copies the origin without scaling it. Selection at 004F9BA2 uses +9C.
- **Span.** Setup object constructor 00480390 initializes its +4 dword to 25. The pointer stored at owner +28 at 0047A076 passes through 0047A64D and 0047BACE to the stage call at 0047AE48. Parser slot +28 reads setup +4 at 004DC36F and copies it to +4218. At 004F34BC–004F3501 the span replaces that input. For every integer input from 0 through 255 the signed multiply and shift gives `20 + floor(30 × input / 255)`. The constructor default therefore yields span 22 and 559 modeled primary slots.
- **Depth.** 004F3507–004F3533 computes `trunc(trunc(span × 128 × 0.5) × float32(0.9))` at +4228. At 004DC473–004DC48F it passes this far value to slot +6C with two 60° angles and near from +4C. For span 22 both tested intermediate precisions give 1267. The saved layout locals hold 55°, 55°, 1 and 1267. The angles already differ from initialization. If the far value persisted, inputs 17 through 25 all fit it. The far value alone cannot identify a unique input.

| Local header | Dimensions | Step | Inferred spacing | X and Z extent from zero |
|---|---:|---:|---:|---:|
| cretaceous13.zon | 64×64 | 16 | 256 | 16384 |
| cretaceous24.zon | 64×64 | 16 | 256 | 16384 |
| trophy_gallery.ZON | 32×32 | 4 | 64 | 2048 |

The gallery row is a header comparison under the same scale. No gallery pass is selected for modification.

### Depth-aware comparison

Use the [discrete sweep](HUNT_SAMPLING.md) with the same four subcell positions and 24 headings. Change the illustrative span from 40 to 22. Intersect closed unit cells with a horizontal trapezoid using the separating axis test. The near and far planes lie at forward depths 1/256 and 1267/256 grid units. Its side slopes are ±tan(horizontal half angle). Edge contact counts as overlap. The counts below are **views out of 96**, never pixels or rendered frames.

| Output | Angle change drops any old cell | Dropped cell touches old slice | Old list misses target slice | Union misses target slice |
|---|---:|---:|---:|---:|
| 4:3 | 0 | 0 | 0 | 0 |
| 16:10 | 63 | 0 | 0 | 0 |
| 16:9 | 75 | 0 | 0 | 0 |
| 2560×1080 | 89 | 0 | 1 | 0 |
| 3440×1440 | 90 | 0 | 1 | 0 |
| 32:9 | 96 | 0 | 96 | 0 |

For both intermediate ultrawide sizes the sole gap is cell (35,37) at grid position (32.25,32.75) with yaw 345°. That is a synthetic inspection case for ENGINE. No overlap failure was found in the old slice with the old list. The combined list preserves the old order and adds unseen IDs. These counts give no reason to change depth limits or reduce distance, texture quality or object density.

### Edge and corner check

The second sweep takes X from 0.25, 32.25 and 63.25, and Z from 0.75, 32.75 and 63.75. Exclude the center pair. The resulting eight positions and 24 headings give 192 cases, including views looking out of the map. Only cells within the grid count. The reference list covered its own clipped slice in every case. For the wider slice the old list missed coverage in 0 cases at 16:10 and 16:9, 3 each at 2560×1080 and 3440×1440, and 133 at 32:9. The ordered union missed none. This probe uses positions inside boundary cells and does not test a camera outside the grid.

### Reproduction

After the lane gaming check returns `NOT_GAMING`, run from the lane root. The tools use the Python standard library and read only local inputs. They do not load executable code or write to the game.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_setup.py $exe $dump
python -B staged/graphics/hunt_setup.py $exe $dump --edges
python -B staged/graphics/hunt_sampling.py $exe $dump --span 22
python -B staged/graphics/test_hunt_setup.py -v
```

## Not verified

No live parser, camera or list was observed. Setup overrides, alternate parser paths, pitch, terrain elevation, object bounds extending across cells, visibility of actors, shadows, transparency and frame costs remain unverified. A closed-cell intersection can be arbitrarily small. No pixel change or fix is claimed.

## Assumptions

The diagnostic combines the constructor scale and span with saved layout values for a level hunt camera. Keep that assumption separate from measured map headers. Before a wrapper proposal advances, ENGINE should confirm effective +A4, +9C, +4218, +4228 and active near/far together, then check map boundaries, nonzero pitch and the conditional lists. Keep G0–G5 unchanged. There is nothing to apply or roll back.
