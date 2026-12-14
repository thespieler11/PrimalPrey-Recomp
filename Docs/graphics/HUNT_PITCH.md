# Pitch, roll and widescreen visibility

## Verified

**The two horizontal sweeps can miss an elevated point.** With a synthetic 45° pitch, an original 4:3 list plus a second 16:9 list failed to cover one additional grid column in 18 of 96 central poses. That result assumes geometry at unrestricted height. Restricting geometry to one grid step above and below the camera removed all such gaps in the tested poses. Keep the original view available until the real bounds are known.

### Camera path

The [offline tool](../../staged/graphics/hunt_pitch.py) checks the same private image and incident hashes as the [setup study](HUNT_SETUP.md). The following preferred virtual addresses identify the manually reviewed path. The script checks selected operands, virtual slots and captured dispatch targets. It never executes the image.

| Stage | Evidence |
|---|---|
| Position and angles | At 00412576 and 0048BC02 the position multiplier comes from +A4. Both callers scale the three angle components by 005C0FB0, float32 π/180, before calling 00405922 at 004125F2 and 0048BC84. The helper reads parser +88, optionally sets +6C, then calls +64 for position, +68 for angles and +98 for transform submission. |
| Parser | 004DDB70 writes +20/+24/+28. Stored Y includes the signed offset at 00792430, zero in the incident. The raster receives the original position. 004DDBB0 stores angles in +2C/+30/+34 and forwards them via raster +2C. 004DDD80 reads them back. 004DDE90 delegates to raster +38. |
| Separate state | 004DDC30 at parser +70 stores +38/+3C/+40 and also calls raster +28, the **position** setter. A parser readback alone cannot establish that the raster still holds the same position. |
| Raster | 0052A5E0 and 0052A600 store position and angles. 0052A050 initializes scale to (1,1,1), mutable via 0052A640. 0052A689–0052A71B builds the view transform. Inputs to 0079E074 are negative first, positive second and negative third angle. Position is multiplied by −1 for translation. |
| Math dispatch | The incident selects 005BD370 for rotation. Its three-axis case at 005BD3E8 uses 005BBEE0, 005BBF20 and 005BBF60 for X, Y and Z, with the same angle table as the [discrete sweep](HUNT_SAMPLING.md). Matrix routines 005BCAD0 and 005BC6C0 form rows from the stack operand times the EDX operand. 005BC1B0 builds diagonal scale and 005BC130 builds translation. |
| Projection | 0052A85B–0052A89F gives depth multiplier far/(far−near), homogeneous W equal to forward depth and offset −near × multiplier. The model uses the original near and far. The earlier heading-only selection at 004F9BD1 uses +30 and +44. |

For row vectors the reviewed view transform is translation by negative position, scale, Y rotation, X rotation, then Z rotation, in that order. Under unit scale, positive first angle raises the center ray in world Y. The forward vector is (sin(yaw) cos(pitch), sin(pitch), cos(yaw) cos(pitch)). Roll rotates the edges around that ray. This is a statement about coordinates. Input direction and the user's controls remain separate.

### Test method

Use the two hunt headers, inferred spacing 256, span 22, saved near 1, far 1267 and angle 55°. Widen the horizontal projection while preserving the 41.25° vertical view. Invert the view rotation at all eight near and far corners. For a limited Y interval, intersect all twelve edges with both height planes and keep corners inside the interval. Project the convex hull onto XZ and test closed cell overlap. Unrestricted mode allows geometry anywhere along Y. Edge contact counts. The model uses the recorded angle table with idealized matrix arithmetic.

Each row below uses 24 headings in 15° steps, four central positions or eight edge positions from [the setup study](HUNT_SETUP.md), zero roll and either +45° or −45° pitch. The two signs gave identical counts. The original list covered the 4:3 footprint in all these poses.

| Output | Old list misses wider view, central /96 | Combined lists miss wider view, central /96 | Combined lists miss wider view, edges /192 |
|---|---:|---:|---:|
| 16:9 | 75 | 18 | 6 |
| 3440×1440 | 96 | 14 | 6 |
| 32:9 | 96 | 23 | 9 |

With zero roll at 0° or 30° pitch the combined lists covered every tested footprint. At 60° and beyond the unrestricted model also finds gaps in the original 4:3 coverage. The diagnostic counts these separately from columns unique to the wider footprint. Its last column estimates list length if only those new omissions were appended. It does not certify runtime capacity.

With Y limited to [−1,+1] grid steps, both lists together covered the target in all **11,232** comparisons. This covers 13 pitch/roll pairs × 3 aspects × (96 central + 192 edge views). The interval is a sensitivity test. No map height or object height bound has been established.

### Reproducible point

At position (32,32), yaw 0°, pitch +45° and roll 0°, cell (35,33) is absent from both lists. Take a point relative to the camera at (+3.01,+4.30,+1.99) in grid units. Its normalized screen coordinates are approximately (+0.9750,+0.9758) in 16:9 with +Y up. Its X exceeds the central 4:3 limit of +0.75. Its depth is between the clip planes. This interior point avoids relying on a corner touch. The local diagnostic is `Docs/graphics/samples/hunt-pitch.png`.

After the prescribed gaming check returns `NOT_GAMING`, use the following commands separately. Only the optional plot uses the existing local Pillow dependency. It refuses to overwrite an existing image.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_pitch.py $exe $dump
python -B staged/graphics/hunt_pitch.py $exe $dump --edges
python -B staged/graphics/hunt_pitch.py $exe $dump --band -1 1
python -B staged/graphics/hunt_pitch.py $exe $dump --edges --band -1 1
python -B staged/graphics/test_hunt_pitch.py -v
$env:PYTHONPATH = 'Tools/stx/out/deps'
python -B staged/graphics/plot_hunt_pitch.py $exe $dump
```

## Not verified

The incident lacks the parser angle fields and raster pointer at the saved parser address. Global math scratch buffers are reused. No active camera pose, maximum pitch, vertical terrain relief, object bounds, visible gap, performance impact or fix has been measured. The model does not reproduce every x87, reciprocal or SSE rounding step.

## Assumptions

Treat a tilted frustum as a separate acceptance check for any proposed wider world view. Preserve the original order and test added grid columns against actual world bounds, conditional lists, transparency and capacity. If the wider route cannot demonstrate coverage, keep the original view. After approval, Clint can compare the same ridge, canopy and steep downward view at equal height in 4:3 and 16:9, then ultrawide. Check the upper corners, silhouettes, shadows, HUD position and pacing while turning slowly. No config was changed. Nothing to apply or roll back.
