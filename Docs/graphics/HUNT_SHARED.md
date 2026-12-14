# Object and terrain queue budgets

## Verified

**At the sampled 32:9 terrain peak, 24,840 expanded queue records remain, but only 2,995 more consecutive triangles fit the signed source offset.** This is an offline limit under the all-expanded assumption. A large heap allocation alone cannot establish that an extra draw is safe.

### Remaining capacity after terrain

The [replay](../../staged/graphics/hunt_group_budget.py) used the [mode 2 groups and setup poses](HUNT_CONVERSION.md). For each aspect, it retained the first maximum for each queue independently, ran both paths over those groups and checked the record totals. The rows below are separate stress cases. Each column assumes no intervening object writes.

| Aspect | Indexed records free | Expanded records free | Index words free in one expanded run | Additional triangles alone | Additional quads alone |
|---|---:|---:|---:|---:|---:|
| 4:3 | 31,852 | 27,411 | 49,465 | 5,566 | 4,175 |
| 16:9 | 31,697 | 26,501 | 46,735 | 4,656 | 3,492 |
| 3440×1440 | 31,577 | 25,778 | 44,566 | 3,933 | 2,950 |
| 32:9 | 31,440 | 24,840 | 41,752 | 2,995 | 2,246 |

For the indexed column every eligible group contributes one record. For the other columns every eligible triangle contributes one record and three vertices. The last two columns are alternatives. Each additional triangle uses three vertices and three indices. A tag 2 expanded quad uses four vertices and six indices. Both store the first vertex in a signed word. At 32:9 the next vertex is 23,784. The last of 2,995 additional triangles starts at 32,766. Another would start at 32,769, outside the range. The same source array also feeds some indexed object records.

**Peak-pose cross-check.** Each indexed maximum occurred at grid XZ (40.25, 40.75), pitch −75°, yaw 45°. Expanded maxima matched this pose for 4:3 and 16:9. For the other two they occurred at (24.25, 24.75), pitch −75°, yaw 90° and 135° respectively. These are synthetic cameras. The single-texture check used ascending modeled group IDs. It produced indexed batch peaks of 3,309, 3,333, 3,324 and 3,315 words respectively, all below the order-independent 4,350-word bound. That bound leaves at least 61,186 index words in a terrain-only indexed batch. A batch can already be at its 1,450-vertex limit. The next record may start a new batch.

### How the counters interact

Addresses refer to the pinned private build. The [shared queue diagnostic](../../staged/graphics/hunt_shared.py) checks selected call targets, counter operands and tags. The surrounding control flow was read statically.

- At 0050A2BC, 004FE420 zeros both queue counts and the source counts. Terrain at 0050A2DC precedes the traversal at 0050A2E3. The object routine at 00501660 can call itself at 00504BAD and 00509A7A. One cell or node does not imply one queue record.
- The frame calls 004FE480 and 004FE9A0 before consuming the queues. The former compares texture words at 004FE460. The latter passes comparator 00513D40, which reads a float at record offset zero. Preserve observed consumer order. Reordering equal textures to improve a budget could change blending.
- **Indexed queue +47290.** Record +4 selects the tag. Group tag 0x37 carries a pointer. Object tags 0, 7 and 8 use signed descriptor indices into +47340. Tags 0 and 7 also select a part. Their counts come from the referenced mesh. Tags 2 and 3 carry signed +47358 bases and primitive counts, consumed at 0050066E and 00500726. Tag 4 uses a pointer and expands each triangle to three vertices. At 004FEC31–004FEC44 a texture change or a sum over 1,450 vertices starts a fresh batch. At 004FEDF6–004FEDFC an oversized individual record jumps past submission. The diagnostic rejects that case to avoid silent geometry loss.
- **Expanded queue +4728C.** Record +6 selects the tag. At 00500D91–00500E07 a texture change submits pending work, resets +47368 and reloads the index pointer +71DC. Tags 0 and 4 use +4734C source records to form quads. Tags 1, 2 and 3 use +47358 with signed bases at 00501314, 005013AD and 0050147D. Their output sizes in vertices/indices are 3/3, 4/6 and 2/2. The indexed batch limit of 1,450 does not apply to this loop.
- **Shared index storage.** The consumers at 0050A306 and 0050A314 use +71DC at different times. Check the peak per batch. The source arrays and record queues accumulate across object writes even when the consumer starts another batch.

### Later producers

The [declaration audit and placement study](HUNT_PLACEMENTS.md) checks direct writes to the indexed count field and accounts for two quads sharing a single source slot.

Two further calls occur before sorting. Record their contributions separately.

| Call | Indexed tag | Source at +8 | Resolved vertices / indices |
|---|---|---|---:|
| 0050A2EA → 004FD2C0 | 1 or 6 at 004FD969 / 004FD9C9 | +4734C slot | 4 / 6 |
| 0050A2F1 → 0050A660 | 0x47 at 0050AC98 | +47358 base | 3 / 3 |

The first routine can also append to the expanded queue or call 00501660 at 004FDDB2. The second requests three vertices at 0050AC96. Indexed consumers converge on 005001F0 for tags 1 and 6 and use 00500B64 for 0x47. In the reviewed append sequences, stores to the texture, tag and source fields are visible. The source of the +2 vertex declaration still needs verification. The diagnostic requires an explicit matching `declared` count for those three tags. This uncertainty alone establishes no rendering defect.

### Camera transitions

The [storage reader](../../staged/graphics/hunt_queue_storage.py) verifies the size operand, allocator call and destination for each request. The table gives entry counts requested along each path. The override compares span +4218 with 100 and 250 at 004FE223 and 004FE282. Restore follows the separate allocation sequence at 004FDFA1–004FE033. See the [primary list limits](HUNT_CAPACITY.md) for the separate 187-cell issue.

| Route | +4734C | +47340 | +47358 | +47364 | Each queue | +4737C | +71DC |
|---|---:|---:|---:|---:|---:|---:|---:|
| Setup | 512 | 1,024 | 8,192 | 16,384 | 32,768 | 4,096 | 65,536 |
| Override 1–99 or restore | 16,384 | 16,384 | 32,768 | 65,536 | 32,768 | 32,768 | 65,536 |
| Override 100–249 | 65,536 | 65,536 | 131,072 | 131,072 | 131,072 | 32,768 | 65,536 |
| Override ≥250 | 262,144 | 262,144 | 262,144 | 262,144 | 262,144 | 32,768 | 65,536 |

Entry sizes in the same order are 44, 12, 44, 24, 12, 44 and 2 bytes. The table describes requests only. The reviewed replacement sequences write pointers. The growth helpers also read capacity fields, including +47354 and +4736C. Treat their live values and actual allocated sizes as separate observations. Do not invoke the overhead camera operation to gain space.

### Reproduction and ENGINE handoff

Check the gaming lock before each command from the lane root. Stop on GAMING. Both tools use the standard library with private read-only inputs.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_group_budget.py $exe $dump
python -B staged/graphics/hunt_queue_storage.py $exe
python -B staged/graphics/test_hunt_shared.py
python -B staged/graphics/test_hunt_queue_storage.py
```

For a future approved observation, sample counters after reset, after terrain, after object traversal and before each consumer. Include the intervening producers. Record only numeric summaries. Resolve each record to texture, tag, vertex and index counts, signed source and part where applicable. Omit pointers. Compare the producer's declared count with actual geometry before using the replay. Pass each queue separately in post-sort order to `measure(entries, indexed=...)`. Use the setup ceiling of 32,768 records even for larger requested arrays until the live route is established. Reject unknown tags, mismatch, skipped geometry, out-of-range bases or uncertain storage. Preserve the original view.

## Not verified

Actual object loads, material branches, native ordering, live capacity metadata, source bounds, allocation success and visual quality remain open. The diagnostic checks counts and representability. It cannot establish the validity of source references, geometry or individual indices. No game launch, capture, patch, deployment or rollback occurred.

## Assumptions

Synthetic poses and group predictions follow the prior study. The single-texture replay is a stress case. Heap growth must succeed independently. The two alternatives never double-charge a terrain group. Keep G0–G5 unchanged pending Clint's separate Play-Test.
