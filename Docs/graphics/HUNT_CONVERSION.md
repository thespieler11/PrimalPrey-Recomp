# Mode 2 coverage and buffer limits

## Verified

**The earlier 16:9 example does not demonstrate a hole in the modeled mode 2 pass.** Face 43764 has no reference in the 110 selected cells, but another face supplies its group 17726. Its code 2 also fails this pass's bit-zero test. The [file geometry result](HUNT_FACES.md) still holds. For ENGINE, the strongest remaining cases in this sample are three steep views at 32:9.

### From faces to groups

The [converter diagnostic](../../staged/graphics/hunt_conversion.py) used the three [hash-pinned maps](HUNT_MESH.md) and the private executable. Preferred x86 addresses below describe the reviewed build. The numbers are offline predictions. Each layer was assigned exactly once, including layers on faces without cell links.

| Map | Layers | Groups | Group-local vertices | Peak vertices / triangles per group | First / later filtered cell references |
|---|---:|---:|---:|---:|---:|
| cretaceous13 | 105,657 | 17,736 | 139,871 | 11 / 9 | 32,739 / 43,616 |
| cretaceous24 | 105,657 | 17,736 | 139,871 | 11 / 9 | 32,739 / 43,616 |
| Gallery | 7,789 | 3,112 | 13,935 | 14 / 13 | 8,567 / 0 |

1. At 00538730–00538854 the converter copies a face code, UV coordinates and packed corner colors. At 0053769E–005379E7 it creates a 56-byte record for each face layer. Vertex matching uses the six source floats, two UV floats and all four color bytes. An attribute seam can separate corners with identical positions.
2. At 00537B31–00537C78 the converter matches unordered endpoint IDs and the texture word. On a hit, 00537EE3–00537F57 links the new edge to the first owner and updates that owner's reverse link. The hunts had no hits beyond the second owner. The gallery had 40 extra hits and one collapsed triangle, face 68. Its only neighbors were itself. The model rejects a collapsed triangle connected to another record.
3. At 00537D67–00537FE3 each lowest unassigned record seeds three walks, starting on successive edges. Search cyclically from the incoming edge for an unassigned neighbor matching face code, first-layer flag and texture. Each walk takes at most four steps. The seed and three walks give at most 13 triangles. At 00538173–005382FD the code maps the corners to group-local indices. Counts at +0A and +10 describe local vertices and triangles. The [cell filter](HUNT_GROUPS.md) then removes repeated groups within each cell.
4. The code follows the seed into group +0 at 00537DC6, 00539596 and 004F5285. The renderer clears prior marks at 004FAF07. Calls at 004FAFCC and 004FB7AE mark a group once across selected cells using 004EAD30. Both lists test bit zero at 004FB008 and 004FB7EA. Later layers require +42A0 nonzero. The visited-ID cleanup uses unsigned words. All modeled IDs fit.

### Coverage replay

The [replay](../../staged/graphics/hunt_group_budget.py) uses the same 1,152 synthetic views per aspect on cretaceous13 as the face check. Each count is a number of **views** with at least one intersecting face missed. For group coverage a face must pass bit zero and have at least one layer group absent from all selected cells. Both lists are enabled. The combined selection retains the original and adds the wider horizontal sweep.

| Aspect | Raw original | Raw combined | Group original | Group combined |
|---|---:|---:|---:|---:|
| 16:9 | 4 | 2 | 0 | 0 |
| 3440×1440 | 16 | 0 | 0 | 0 |
| 32:9 | 419 | 9 | 295 | 3 |

All three remaining cases share grid XZ (8.25, 56.75), roll zero. Each missing pair includes a first layer and a later layer. Adding the projected columns covered all missing groups in the sample.

| Pitch | Yaw | Missing group pairs | Combined → extended cells |
|---|---:|---|---:|
| −75° | 45° | 13285/6, 13522/3, 13524/5 | 140 → 156 |
| −60° | 45° | 13522/3 | 140 → 146 |
| −75° | 225° | 13522/3, 13524/5 | 157 → 173 |

Those three extensions fit 187 slots. **Keep 32:9 on hold.** Another 258 sampled views exceed the [restore allocation](HUNT_CAPACITY.md) with the complete extension. Choosing coverage from static faces alone would ignore dynamic objects and other passes.

### Buffer limits

The [shared queue analysis](HUNT_SHARED.md) follows object writes after terrain, checks the peak poses and separates frame-level source offsets from batch index storage.

The frame resets counters at 0050A2BC through 004FE420, then calls 004FAF00 for mode 2. These are separate maximum loads from that call alone, assuming successful texture resolution. Wider rows use the complete column extension under the setup allocation. The 4:3 row bypasses the extension.

| Aspect | Visited groups | Eligible groups | Sum of local vertices | Triangles | Expanded vertices | Poses reaching 8,192 expanded vertices |
|---|---:|---:|---:|---:|---:|---:|
| 4:3 | 962 | 916 | 7,152 | 5,357 | 16,071 | 900 |
| 16:9 | 1,125 | 1,071 | 8,362 | 6,267 | 18,801 | 922 |
| 3440×1440 | 1,252 | 1,191 | 9,282 | 6,990 | 20,970 | 954 |
| 32:9 | 1,394 | 1,328 | 10,448 | 7,928 | 23,784 | 1,037 |

- **Two queues.** At 004F3610–004F3635 each receives 0x60000 bytes, or 32,768 records of 12 bytes. Texture +528 selects one path per group. If zero, +47290 receives one record tagged 0x37 per eligible group. Otherwise +4728C receives one per triangle. The last three load columns describe hypothetical extremes. Never add the two branches for the same group.
- **Indexed branch.** The descriptors at 0052AE30 and 0052AE72 specify 1,450 vertices. At 004FEC31–004FEC44 a texture change or an excess over that limit ends a batch. At 004FF00F–004FF076 each triangle contributes three word indices relative to the group base in the batch. Setup at 004F36B5–004F36D7 supplies 65,536 words at +71DC. For batches containing only these hunt groups, the maximum ratio of indices to local vertices gives a bound of 4,350 indices per batch in any order.
- **Expanded branch.** The +47358 array starts at 8,192 vertices of 44 bytes. At 004F30F0 capacity doubles until strictly greater than demand, including on an exact fit. From setup the peak would require 16,384 slots at 4:3 and 32,768 for each wider row. Record +8 stores the triangle's starting vertex as a word at 004FB3D5. The copy at 00501314 sign-extends it. Require every base to fit 0…32,767 independently of heap capacity. The largest modeled last base is 23,781.
- **Shared writers.** At 0050A2E3 the object traversal follows terrain. Its call at 00509D06 enters 00501660. Examples include queue increments at 00502286 and 00502836 and an expanded vertex reservation at 005023C7. Both queues are consumed later at 0050A306 and 0050A314. This prevents certifying whole-frame safety from the table.

### Reproduction

From the lane root, run the gaming check before each command and stop on GAMING. No game process, image export or installation is needed.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_conversion.py $exe
python -B staged/graphics/hunt_group_budget.py $exe $dump
python -B staged/graphics/test_hunt_conversion.py
python -B staged/graphics/test_hunt_group_budget.py
```

## Not verified

No live group ID, pitch limit, material route, mixed batch, occlusion, frame cost, visual gap or fix has been verified. No game or wrapper was launched or modified. No capture or rollback is needed.

## Assumptions

Equal finite corner attributes reach the same spatial bucket. Source flags survive loading. Both passes run and every texture resolves. The replay uses the prior synthetic camera model. Keep the original view whenever capacity or coverage is unknown. Before a trial, cross-check representative group records, actual object contributions and batch resets with ENGINE. G0 versus G1 remains separate and awaits clearance.
