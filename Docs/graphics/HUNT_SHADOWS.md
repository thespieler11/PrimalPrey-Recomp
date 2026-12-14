# Shadow resolution and wider views

## Verified

**Keep the original shadow tiers for now.** The renderer requests three sizes, then generates texture data using the selected dimensions. Upscaling Generic_Shadow.stx alone would leave these requests unchanged. A separate geometry limit matters when widening the view.

The [offline check](../../staged/graphics/hunt_shadows.py) reads the pinned image and assets. Addresses below are preferred x86 VAs for the [ENGINE handoff](../../AGENT_COMMS/lanes/graphics-engine.md) build.

### Texture generation

The file Home/2d art/Overlays/Generic_Shadow.stx is 64×64, 5551, with five stored mip levels. At 004F7650 the engine allocates 56 records of 60 bytes at +47298 and three working records at +4729C. Initialization references the generic shadow and formats WORK and numbered S requests at 004F7694–004F77AF. Tables at 005FCE24, 005FCE30 and 005FCE40 supply side lengths, counts and cumulative ends.

| Slot indices | Requests | Dimensions | Bytes cleared per refresh |
|---|---:|---:|---:|
| 0–7 | 8 | 64×64 | 8,192 |
| 8–23 | 16 | 32×32 | 2,048 |
| 24–55 | 32 | 16×16 | 512 |

At 0050AB4C–0050AB60 the selected side sets both descriptor +228 and +22C. The refresh at 005128D0 uses the width to construct a table of words at 005128E3–00512970. After a successful surface access, 005129DB–005129FC fills width × height × 2 consecutive bytes with FF. One clear per slot totals 114,688 bytes. This measures the clear alone. Doubling both sides would quadruple those bytes at equal refresh counts.

Calls at 00512A46 and 00512A9B traverse linked geometry through +288 and +28C. The latter uses both dimensions at 00512678 and 0051269D. A byte test at 00512B0F selects between a slot handle routed through +5C (004DD900) and a surface operation with an explicit rectangle at 00512B93. Before considering a higher-resolution native path, check the table length, row pitch, working surfaces, geometry mapping and both update routes. Preserve the original fallback and compare contact shape, edge softness, motion and tier transitions at matched framing.

### Receiver geometry

1. Object submission checks 80 at 00502E11–00502E1A. The descriptor array at +47294 holds 80 records of 0x230 bytes, each initialized with +94 set to −1 at 004F3660–004F369F. This is separate from the 56 texture slots.
2. The call at 0050A2F1 follows object traversal. In 0050A660 the cache can keep, reactivate or clear slots. The build through +25C at 0050ABA3 reaches 00512E30 and resets descriptor +214 for a fresh build. The +264 call at 0051316E enters 00511A80 and derives clamped grid bounds from descriptor coordinates and padding.
3. Mode 2 reads cell +20/+24 at 00511FA2–00511FE2. These are first-layer intermediate references. The converted terrain groups use +30/+34. The shadow path filters flag bit zero, marks intermediate IDs through 004EAE60 and can test six planes at 0051202E–005120D8 before +290 dispatch.
4. At 00510828 the signed comparison skips counts **greater than 482**. A count of 482 can increment at 00510866. The modeled maximum is **483 triangles**. The +26C path at 005121B0 copies +214 into slot +30, with 72 and 36 bytes of array storage per triangle. Early paths can leave +30 zero.
5. Emission at 0050AC19–0050B143 visits the first **56 descriptor positions**. It skips negative +94 and uses the referenced state-1 slot's positive +30 count. Count repeated references separately. Each triangle appends an indexed 0x47 record, uses +47350 for its source base and advances it by three. At 00500B64 the consumer sign-extends the base at record +8 and copies three 44-byte vertices from +47358. It adds three index words.

### Marker reuse

The [receiver replay](HUNT_RECEIVERS.md) follows the remaining reset callers, checks the cache timer boundary and measures both marker policies on adjacent map cells. It also records the saved bypass and padding values.

At 00511FE2 the test-and-mark call precedes the plane tests. A previously marked ID skips to 00512110. The cleanup at 00512159 calls 004EAC50, which uses +471FC. The mark at 004EAE60 uses +47230. A separate route after submission runs from 0050A34B through 0050B1A0. The conditional call at 0050B501 dispatches +1BC to 004EACD0. When +10 and +47268 both equal two it reaches 004EAEB0 and clears the recorded +47230 bytes. This establishes a possible reset later in the frame. It does not prove a reset between shadow builds.

### Map measurements

Each entry gives the peak distinct eligible first layers and the number of windows above 483 out of all in-bounds squares. Both hunts returned identical counts. The calculation unions first layers across cells before plane rejection and uses no camera visibility list.

| Square side in cells | Each Cretaceous hunt | Trophy gallery |
|---:|---:|---:|
| 1 | 62 · 0/4,096 | 104 · 0/1,024 |
| 2 | 154 · 0/3,969 | 239 · 0/961 |
| 3 | 236 · 0/3,844 | 450 · 0/900 |
| 4 | 302 · 0/3,721 | 642 · 15/841 |
| 5 | 387 · 0/3,600 | 790 · 36/784 |
| 6 | 530 · 86/3,481 | 929 · 111/729 |
| 8 | 885 · 2,909/3,249 | 1,159 · 499/625 |

### Terrain and shadows together

For starting source count V and indexed record count Q, remaining consecutive triangle capacity is the smaller of 32,768 − Q and max(0, floor((32,767 − V) / 3) + 1). This only checks the signed **start** and setup queue. At zero prior use 10,923 starts fit. Saturating all 56 visits would request 27,048 records and 81,144 source vertices. The arithmetic alone cannot establish that such a frame is reachable.

The [replay](../../staged/graphics/hunt_group_budget.py) uses 1,152 [synthetic poses](HUNT_CONVERSION.md) per aspect on cretaceous13, all terrain expanded and Q = 0. The stress column charges each of 56 visits the densest single hunt cell, 62 triangles each, for 3,472 total.

| View | Peak V | Remaining triangles | Full 483 visits + remainder | Stress cases over limit |
|---|---:|---:|---:|---:|
| 4:3 | 16,071 | 5,566 | 11 + 253 | 0 |
| 16:9 | 18,801 | 4,656 | 9 + 309 | 0 |
| 3440×1440 | 20,970 | 3,933 | 8 + 69 | 0 |
| 32:9 | 23,784 | 2,995 | 6 + 97 | 26 |

All 26 also exceeded the [187-cell restore grid](HUNT_CAPACITY.md). The [split quad case](HUNT_PLACEMENTS.md) uses a separate +4734C counter. Other producers can consume either queue and advance V. A batch reset cannot correct a previously encoded source offset.

### Reproduction

From the graphics worktree, check the gaming lock before each Python command. Stop on GAMING. Read-only inputs only.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_shadows.py $exe
python -B staged/graphics/hunt_group_budget.py $exe $dump
python -B staged/graphics/test_hunt_shadows.py
```

## Not verified

No observed occupancy, active refresh branch, dimensions on the device, receiver extent, marker lifetime, plane rejection rate, actual overflow, visual change or crash explanation. No game launch, capture or deployment.

## Assumptions

The square sizes probe density only. Actual bounds, marker reuse, cached geometry and object placement may yield different counts. A future approved observation needs the 56 +94 values, slot states and +30 counts, and pre/post +47350 and +4732C. Compare both deltas with demand(). Also verify the [indexed declaration](HUNT_PLACEMENTS.md) at +2 equals three before replaying mixed batches. Preserve the reference view whenever any required state is unresolved. G0–G5 stay unchanged. There is nothing to apply or roll back.
