# Indexed counts and split quads

## Verified

**The three late append paths leave both bytes of the indexed vertex count untouched in their direct stores.** The consumer checks those bytes. A wider view can change which objects are submitted, so require observed counts before relying on a mixed batch replay. This is a static finding on the pinned build.

### What the count audit establishes

The [declaration audit](../../staged/graphics/hunt_declarations.py) checks the indexed queue pointer at +47290 and records the byte ranges written through it. Offsets are within each 12-byte record. Addresses below are preferred x86 virtual addresses.

| Tag | Append region | Direct writes | Resolved vertices |
|---|---|---|---|
| 0x37 terrain control | 004FB03C–004FB0F4 | +0…+4 and +8…+B | Group-local count stored at +2 |
| 1 | 004FD95A–004FD9A8 | +0…+1, +4, +8…+9 | 4 |
| 6 | 004FD9BA–004FDA08 | +0…+1, +4, +8…+9 | 4 |
| 0x47 | 0050AC6F–0050ACD6 | +0…+1, +4, +8…+9 | 3 |

The two late routines have six and three direct references to +47290 respectively. All nine are accounted for above. The frame reset at 004FE420 clears counters. The sort at 004FE480 uses a texture comparator at 004FE460. Its explicit non-stack stores form 12 triples of dwords at offsets 0, 4 and 8. The helper at 005171E0 has two more triples. These moves carry the count with the rest of the record. No separate count assignment was identified there.

For a matching texture, 004FEC38 reads +2 as a signed word and adds it to the current batch size before comparing with 1,450. After a reset, 004FEDF6 compares the individual count with 1,450. The later consumers emit fixed shapes for the three tags. Keep the [shared replay](HUNT_SHARED.md) requirement for explicit matching declarations of 4, 4 and 3. Do not substitute those expected values for missing observations.

### One source can produce two draws

At 004FD519–004FD58C the renderer walks the selected primary cells in reverse. It reads each cell's pointer at +0 and signed count at +4. Each entry advances by 60 bytes. For an eligible direct quad, 004FD780–004FD7C4 compares a vertical span with the per-cell value from +71EC. It stores a single-precision fraction. Texture +528 selects the route. The two tests on the fraction are independent.

| Stored fraction | Indexed tags | Expanded tags | Source slots | Output vertices / indices |
|---|---|---|---:|---:|
| 0 | 1 | 0 | 1 | 4 / 6 |
| Between 0 and 1 | 1 then 6 | 0 then 4 | 1 | 8 / 12 |
| 1 | 6 | 4 | 1 | 4 / 6 |

The two records share a +4734C source slot. They may separate during sorting. A synthetic regression starts an indexed batch at 1,446 vertices. Its first quad exactly fills the batch and the second begins another. Treating the source as a single draw would miss that boundary.

### Map contribution

The [placement reader](../../staged/graphics/hunt_placements.py) checks the three file hashes and section boundaries, skips names and coordinates, and reports only counts. Type 12 holds two tables of length-prefixed names. Type 13 starts with a count, then a 97-byte fixed portion per definition and eight bytes per coordinate pair. Its end matches the pinned type 15 header in all three files.

| Map | Type 12 table counts | Definitions | Coordinate pairs | Placement requests | Possible direct sources | Possible object sources |
|---|---:|---:|---:|---:|---:|---:|
| cretaceous13 | 2 / 14 | 41 | 1,873 | 3,795 | 320 | 3,550 |
| cretaceous24 | 2 / 14 | 41 | 1,873 | 3,795 | 320 | 3,550 |
| Gallery | 0 / 7 | 18 | 703 | 377 | 0 | 377 |

- The type dispatch at 00531A94 leads to 00532678 and 005327A8. The first table's count becomes +472EC at 004F6541. At 004F6720 and 004F672E the parser calls slot +240 twice. Its target 004F6B80 counts entries, then allocates and fills each cell. The first word of each definition supplies a request count. At 004F7049–004F7097 each outer iteration can add at most one candidate. Further eligibility checks can skip an entry.
- At 004F70BE–004F70F4 the selector uses a remainder modulo five. At 004F73A7–004F73C6 it copies paired primary and alternate IDs into entry +6 and +8. The paired arrays start at file offsets 17 and 27 within each definition. The renderer can substitute an alternate below the first-table count for a primary at or above it at 004FD602–004FD633. A later comparison at 004FD6B2 can divert an object to a separate path that calls 00501660.
- The two possible-source columns overlap by 75 requests per hunt. A definition contributes its request count at most once to each column. Summing both columns would count some requests twice. Actual placement, filtering and material choices remain unknown.

### Expanded stress case

Charge all 320 possible direct hunt sources to **every** expanded terrain peak, each with two quads. This adds 640 records, 2,560 output vertices and 3,840 index words. These sources use +4734C separately from the +47358 terrain array. The following results use one synthetic texture run on cretaceous13. They exclude the separate object path, 0x47 and other contributors.

| Aspect | Records | Output vertices | Index words | Index words remaining |
|---|---:|---:|---:|---:|
| 4:3 | 5,997 | 18,631 | 19,911 | 45,625 |
| 16:9 | 6,907 | 21,361 | 22,641 | 42,895 |
| 3440×1440 | 7,630 | 23,530 | 24,810 | 40,726 |
| 32:9 | 8,568 | 26,344 | 27,624 | 37,912 |

The [187-cell restore limit](HUNT_CAPACITY.md) still blocks some 32:9 views. No aspect is cleared by these results.

### Reproduction

Run the gaming check before each command from the graphics lane root and stop on GAMING. Only the declaration audit needs the existing local [Capstone](https://www.capstone-engine.org/) 5.0.9 package. Its distribution includes LICENSE.TXT under capstone-5.0.9.dist-info. No library, game data or executable is included in the commit.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
$env:PYTHONPATH = 'Tools/stx/out/deps'
python -B staged/graphics/hunt_declarations.py $exe
python -B staged/graphics/hunt_placements.py $exe
python -B staged/graphics/hunt_group_budget.py $exe $dump
python -B staged/graphics/test_hunt_declarations.py
python -B staged/graphics/test_hunt_placements.py
```

## Not verified

No live count, source history, aliased write, material assignment, visibility defect or performance change is established. The pinned incident memory list lacks the parser queue fields needed for this comparison. During a future approved observation, compare +2 immediately after each append, after sorting and at consumption. Also record whether each half shares the same source and whether a batch boundary intervenes. Keep the original view on any mismatch.

## Assumptions

The map bounds use the reviewed type 13 path, valid five-way selection, one fill pass and one visit per selected cell. They exclude unrelated spawns, added content and nested draws. The split check assumes a finite fraction from 0 through 1. The single-run stress case intentionally combines the whole map's possible direct sources with each synthetic terrain peak. No application, capture or rollback is required.
