# Discrete grid selection · widescreen diagnostic

## Verified

**Changing only the selection angle can discard original cells in the model.** At 16:9 this happened in 87 of 96 synthetic views. In 56 of those views at least one dropped cell center was inside the old horizontal angle. Keeping the old ordered list and appending only new entries retained every original in every comparison.

The [continuous model](HUNT_VISIBILITY.md) measured the area of a proposed enlarged polygon. This second model asks which individual cells a stepped sampler visits. An enclosing polygon does not guarantee the same sample positions. The comparison below deliberately tests a naive angle change as the alternative to preserving the original list.

### Source and limits of the reconstruction

- Verified the build and incident hashes from [projection.py](../../staged/graphics/projection.py). The incident MemoryList contains the graphics direction table, constants and selected function pointers. The [sampling tool](../../staged/graphics/hunt_sampling.py) reads them locally. No table data or dump bytes are saved.
- Dispatch 0079E084 points to 005BA890. It converts an angle into a biased floating index using the recorded scale at 007AE144 and bias 49152 at 007AE180. Quadrant bits and the 16,385-value quarter table beginning at 0079E110 produce the signed coordinate pair. Sign constants at 007AE160 and 007AE164 match. A local check against sine and cosine every tenth of a degree from −360° to +360° gave a maximum vector difference below 0.00005.
- Dispatch 0079E0EC points to 005BDC00. Its CVTTSS2SI truncates a single-precision value. The distinct call through 0059B058 uses the imported `_ftol`. The three sections begin at 004F9E95, 004FA18C and 004FA471. In cell units the row count uses the longer edge divided by 0.5, plus 2. The span along a row uses the larger absolute coordinate difference divided by 0.75, plus 0.5. The loop uses the converted count plus one sample. The increments use the floating denominator. Repeated single-precision stores matter here.
- Both hunting map headers begin with SMAP 02 02 and 64×64. This supplies a plausible synthetic grid size. The gallery header reads 32×32. No map content, gameplay position or heap object was loaded into the model.

### Comparison

The [setup and depth check](HUNT_SETUP.md) repeats this experiment at the constructor-derived span of 22. It distinguishes losses anywhere in the grid from cells touching a level camera's near-to-far footprint.

Use 55° from the saved parser values, synthetic span 40, the four positions (32,32), (32.25,32.75), (32.5,32.5), (32.99,32.01) and headings from 0° to 345° at 15° intervals. The reference produced 338–350 distinct cells. The comparison substitutes the [Hor+ angle](../../AGENT_COMMS/lanes/graphics-engine.md) at the grid calculation only. Each case compares its own reference and proposed sets.

| Viewport | Cases dropping cells / 96 | Cases losing an original-angle center / 96 | Largest loss in one view | Peak retained union |
|---|---:|---:|---:|---:|
| 1152×864 | 0 | 0 | 0 | 350 |
| 1920×1200 | 86 | 58 | 5 | 383 |
| 1920×1080 | 87 | 56 | 8 | 409 |
| 2560×1080 | 96 | 95 | 12 | 464 |
| 3440×1440 | 96 | 95 | 12 | 466 |
| 5120×1440 | 96 | 96 | 15 | 545 |

**Matched example.** At (32.25,32.75), yaw 0°, the original selects 345 cells. The 16:9 sweep selects 391. It drops (19,48), (44,48), (28,52) and (36,52). The latter two centers fall inside ±27.5°. Keeping the 345 original IDs first and adding 50 distinct IDs yields 395. With room for just 394 the test rejects the entire proposal. See the local chart `Docs/graphics/samples/hunt-cells.png`.

The count expression at 004F3530–004F356A uses ceil of (span + 4)² × 3.141592 × 0.26315789803903855. For examples with spans 20, 40 and 50 it gives 477, 1601 and 2411 slots per primary list. The corresponding peak union sizes at 3440×1440 were 139, 466 and 702. No capacity issue appeared in those modeled lists. This says nothing about runtime space in other lists or work buffers.

### Reproduction

From the graphics lane root, after the gaming check, use the standard library for inspection and tests. Optional plots require the [existing Pillow dependency](../../Tools/stx/README.md). The plot command refuses to replace the local image. The model never launches either input.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_sampling.py $exe $dump --span 40
python -B staged/graphics/test_hunt_sampling.py -v
$env:PYTHONPATH = 'Tools/stx/out/deps'
python -B staged/graphics/plot_hunt_sampling.py $dump
```

## Not verified

No visible terrain loss is established. The angle test considers a cell's center bearing only. Distance, occlusion, height, pitch and per-object visibility are outside its scope. The incident math dispatch does not prove the state of an earlier frame. Double intermediates approximate x87 arithmetic. The diagnostic uses normalized spacing and synthetic inputs. The chosen spans do not establish the active span or a setting-to-span mapping. No wrapper change, color change, config application or live run.

## Assumptions

Prefer an opt-in, two-pass selection experiment only after ENGINE checks the contract. Retain reference visitation order, validate added IDs and reapply eligibility for both subset lists. Before promotion, check transparency order and whether new work affects old cells, shadows, resource limits, pacing or level of detail. Reject the full wider route on any loss. Fall back to the untouched reference without reducing detail. Keep G0–G5 unchanged.
