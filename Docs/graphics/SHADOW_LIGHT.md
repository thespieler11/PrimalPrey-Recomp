# Lighting controls for the G1 and Q2 comparison

## Verified

**Match in-game time, weather, actor and camera distance before judging shadow edges.** The two [shadow renderers](SHADOW_QUALITY.md) start with the same lighting calculation. In the offline model a one-minute change can move the fill byte from 65 to 191. The byte feeds an intermediate buffer. Its value alone cannot predict visible brightness.

The [calendar model](../../staged/graphics/shadow_light.py) checked all 525,600 combinations of day number and minute. Across all 365 days, the modeled fill stays at 191 from **08:39 through 16:21** inclusive when this writer runs. Use comparable bright scenes in that range if available. Leave settings and session controls unchanged.

The local [diagnostic chart](samples/shadow-light.png) compares day 180 with day 365. It contains only calculated values. The plot generator is committed and its PNG stays in the ignored samples directory on EVE.

| Day | Computed start and end | Fill 191 interval from the constant branch | Fill just before → first | Last → just after |
|---|---|---|---:|---:|
| 1 | 07:59–17:01 | 08:34–16:26 | 100 → 191 | 191 → 151 |
| 90 and 270 | 06:30–18:30 | 07:17–17:43 | 82 → 191 | 191 → 123 |
| 180 | 05:00–20:00 | 05:58–19:02 | 65 → 191 | 191 → 98 |
| 365 | 08:05–16:55 | 08:39–16:21 | 102 → 191 | 191 → 153 |

### From the weather record to the rasterizer

All addresses are preferred virtual addresses in the pinned private build. Offsets are hex.

- Parser slot +154 at 00513940 returns the record at parser +254. Record +10 is therefore parser +264. Keep this data field distinct from virtual slot +264 used to [scan receivers](HUNT_RECEIVERS.md). Direct initialization paths at 004F58A7 and 0050D3F7 store zero. The separate path at 0049200D–00492020 stores 1.0 through the getter. Do not assume the weather writer is the only source.
- At 00473681 the owner passes its +10 parser and +40 time object into 004D549C. The enabled path calls the getter at 004D54E8. At 004D565A the helper at 004D7376 splits rand modulo 100 at 42 and 84. All three reviewed branches pass the record to 0045D888 at 004D56C0, 004D573A or 004D57B1. They write different neighboring +14/+18/+1C/+28 values. The third references WeatherElementRain. A matching fill does not guarantee identical weather or lighting.
- During updates, 004726CB reaches 004D5DC5. The unsigned test at 004D5FAF requires the clock counter to exceed the saved deadline. The path through 004D5FC5 and 004D5FD6 passes the record to 004D6DBC. Calls at 004D7036 and 004D7103 can recompute +10. At 004D7110 the next deadline is the counter plus 1,500. Branches can skip recomputation, and cached shadows can skip regeneration. The sweep models fresh evaluations, independent of real-time cadence.
- At 00512AC3–00512AE9 the renderer computes `trunc((1 − scalar) × 255)` and passes the result to +28. The two AA routines forward it at 00529A60 and 00529C81. The interior span fills at 00529561 and 0052969F use its low byte.

### Time calculation

The helper at 005794B0 sums the month lengths preceding the supplied month and adds the day. February contributes 28 even if supplied February 29, which therefore shares ordinal 60 with March 1. At 00579600 the offset is `180 − abs(180 − ordinal)`. Start is 480 minus that offset, and end is 1,020 plus that offset, in minutes. This yields a negative offset for the final five days. Preserve that behavior in the reference model.

At 0045D91F–0045D963 the writer uses hour × 60 plus minute. It caps elapsed minutes at the span and allows negative elapsed values. With p equal to the stored float near π, the constant branch tests `−sin(p − float32(p × elapsed / span)) ≤ −0.2`. That branch stores 0.25 at 0045DA4B. Otherwise the writer starts at 1, subtracts 0.006 per minute short of 100 elapsed and 0.009 per minute short of 100 remaining, then floors the result at 0.03. This explains both the morning and evening steps and their unequal heights.

Two models using wider intermediates and narrower float32 operations agreed with an independent interval calculation using `ceil(span × asin(0.2) / π)` on both edges for every modeled minute. The fill differed at the computed start minute only, once per day, by one byte (152 versus 153). This bounds the difference between the two calculations tested.

### Row weighting and quantization

The [row model](../../staged/graphics/shadow_rows.py) checks the saved dispatch table for dot product, minimum and maximum. At 00513058–00513168 the engine takes the maximum of zero and eight transformed corners of the descriptor bounds, then limits it to one. The coordinate uses descriptor +E0, +F0, +100 and translation +110. The result reaches the refresh at 0051319A.

For side S and factor F, `N = trunc(S × F)`. At 005128E3–00512970 the first N table entries descend as `trunc((N − 1 − row) × 255 × F / N)`. Remaining rows are zero. With N zero the loop is skipped. Both AA routines read the low byte of each word through +4038 and skip the outer rows. Even F = 1 cannot give an interior row weight of 255. The earlier full-weight example in the [quality trace](SHADOW_QUALITY.md) is a synthetic upper test.

For the constant fill of 191, each binary coverage block contains zero or 191 per sample. The table counts interior rows on which Q2 can produce more distinct 16-bit lookup words than G1, across all possible covered-sample counts. Equal fractions gave identical words at all 256 tested row weights.

| Side | F = 0.25 | F = 0.50 | F = 0.75 | F = 1 | Peak interior weight at F = 1 | Peak G1 / Q2 words at F = 1 |
|---|---:|---:|---:|---:|---:|---:|
| 16 | 0/14 | 0/14 | 4/14 | 8/14 | 223 | 5 / 11 |
| 32 | 0/30 | 2/30 | 10/30 | 18/30 | 239 | 5 / 12 |
| 64 | 0/62 | 4/62 | 20/62 | 36/62 | 247 | 5 / 12 |

These counts measure possible values. An edge must actually cross a row at an intermediate coverage for the extra precision to matter. Equal counts can still yield different edge positions. Keep the Q2 trial held.

### Reproduction

Run the prescribed graphics gaming check before each Python command and stop on GAMING. From the lane root, the first two commands read the private inputs. The last command uses the existing local Pillow installation and Windows Segoe UI fonts for the diagnostic. It opens the output exclusively and refuses to overwrite an existing plot.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/shadow_light.py $exe
python -B staged/graphics/shadow_rows.py $exe $dump
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
python -B staged/graphics/plot_shadow_light.py
```

## Not verified

The active writer and weather mode in an actual hunt, clock progression, live precision, factor distribution, cache lifetime, visible shadow density and frame cost remain open. No game run, game capture, config application or image-quality improvement is claimed.

## Assumptions

The imported date accessor is interpreted from the month table, field offsets, hour multiplier and call sites. Inputs are finite and use the reviewed parser and math dispatch. Synthetic factors illustrate sensitivity. No claim is made that a particular actor reaches them. Preserve the source behavior pending matched evidence. The diagnostic has no apply or rollback step. The [held Q2 card](../../staged/graphics/SHADOW_Q2.md) governs the separate trial.
