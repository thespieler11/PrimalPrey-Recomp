# Hunt draw lists and map conversion

## Verified

**A raw face list cannot establish the active draw list.** The reviewed loader has a conversion step that changes the map mode and the parser switches to different per-cell arrays. Use the raw map to check geometry and texture references. Before any wider route is accepted, verify the converted lists and live object links separately.

The [subset diagnostic](../../staged/graphics/hunt_subsets.py) checks selected instructions, call targets and the same pinned inputs as [the map reader](HUNT_MESH.md). These are preferred x86 addresses in the supplied private build. No executable code from the game was run.

### From file to parser

| Stage | Observed path |
|---|---|
| Map read | 00531093 and 005310F2 set map +4 to zero before virtual +8 at 0053113F. On the SMAP read path, types 16, 18 and 23 can set map +400C8 to 1. After reading, the zero +4 path at 0053437D branches to 00534817. |
| Conversion | If map +400C8 is 1, calls 00538690 and 00539490 at 0053488C and 005348CB take the loaded geometry and produce output through +400D8…+400F4. The store at 005348DC sets mode 2. |
| Parser initialization | EBX is zeroed at 004F45F8. The loop at 004F48FE initializes cell +1A and the other list counts to zero. 004F498C–004F499B copies the map mode into parser +47268. A 64-byte cell record is addressed through +47288. |
| Mode 1 | 004F49DE–004F4A34 scales XYZ by parser +A4. 004F4ADA–004F4B10 copies the original cell count and indices to +1A/+1C. 004F4BAE copies the second byte of each face. The frame branch at 0050A2CE calls 004FBF70 for this mode. |
| Mode 2 | 004F4FB5 skips the raw cell copy. At 004F53FA–004F55E6 the records from map +400F4 feed cell pairs +20/+24, +28/+2C, +30/+34 and +38/+3C. The frame branch at 0050A2DC calls 004FAF00. It walks the primary grid list and reads +30/+34 at 004FAFAE and 004FAFC2, then +38/+3C at 004FB790 and 004FB7A4. |

This qualifies the earlier [face coverage check](HUNT_FACES.md). Its 36,979 linked faces and specific omitted face are statements about the file geometry. The converted representation may group, duplicate or omit work differently.

### Conditional lists

The three append sequences at 004FA0C6, 004FA3AB and 004FA690 use the same two tests. The subsets can overlap. Counts and order must be derived from the same cell state as the primary list.

- **Cell flag.** The first subset +47384 receives a cell when byte +18 is nonzero. At 004F67E6 a zero +1A count leads directly to writing flag zero at 004F695C. In the reviewed mode 2 initialization, the +1A copy is bypassed. The mode 1 calculation below cannot be substituted for an observed mode 2 flag.
- **Reader of the first subset.** 004FC930 checks the count +47398 and signed word +4310. It copies the selected words to +4738C and can bypass further processing when +4264 equals one. The texture lookup at 004F468A uses `GroundTexture-Water1--24-0`, distinct from the map name below. No direct relative call or jump to 004FC930 or literal pointer to its start was found in the pinned image. Its execution in a normal hunt is unconfirmed.
- **Object links.** The other subset +47388 receives a cell when the head at parser +71F0 indexed by cell is nonzero. Writes at 004E66DF, 004E66FD and 004E6794 show mutable chains. At 0050A2E3 the frame calls 00509AA0. The loop at 00509C65 takes the head, reads the cell flag and conditionally reads +71EC. It follows node +8, uses node +4 bit zero to decide whether to resolve the entry via parser +4200, and requires a non-null object with object +C bit zero set to call 00501660. A separate gated traversal at 00509B7A–00509C56 can visit the whole grid. The presence of a head alone does not imply a draw.

### Water and the mode 1 calculation

The type 15 headers are at decimal offsets 36182, 36186 and 11467 in cretaceous13, cretaceous24 and the gallery respectively. The code at 00532C56–00532CF0 reads a u16 count and u16-length names. Read to the pinned type 16 boundary. Each type 23 layer begins with a u16 index. The script checks every index against the table and cross-checks the water association in both directions.

| Map | Names | Layer references | Water table index | Faces with code 0x43 |
|---|---:|---:|---:|---:|
| cretaceous13 | 13 | 105,657 | 1 | 7,240 |
| cretaceous24 | 13 | 105,657 | 1 | 7,240 |
| Gallery | 14 | 7,789 | 5 | 65 |

Every code 0x43 face uses exactly one layer pointing to `GroundTexture-water--24-0`. No other face uses that index. The two hunt maps also name a separate swamp-water texture. This check does not infer material appearance or runtime texture binding.

The loop at 004F6807 starts at corner index 1. The raw path compares Y ranges of codes 0x07 and 0x43 using the second and third corners of each triangle. Positive uniform scaling leaves these comparisons unchanged. Without code 0x43 the flag is zero. With both codes, it is zero when the 0x43 maximum is at or below the 0x07 minimum. Otherwise it is one if the 0x43 minimum is below the 0x07 maximum, and two in the remaining case.

| Hypothetical mode 1 | Zero | One | Two | Unresolved |
|---|---:|---:|---:|---:|
| Each hunt | 2,704 | 595 | 624 | 173 |
| Gallery | 632 | 388 | 4 | 0 |

The 173 hunt cells with 0x43 but no 0x07 lack a local comparison range. The reviewed loop resets presence flags but the final comparisons do not test 0x07 presence. A sensitivity check carrying the most recent 0x07 range in row-major order gives 85 zeros, 40 ones, 2 twos and 46 still unknown before the first 0x07 sample. This is not a measured flag state. Including corner zero would change six classifications per hunt and three in the gallery.

In the [capacity study's](HUNT_CAPACITY.md) setup-only extension, 159 of 1,152 synthetic 16:9 views add a cell unresolved by the local mode 1 model. The corresponding counts are 163 at 3440×1440 and 199 at 32:9. The diagnostic reports a range for the first subset. It does not fabricate object membership.

### Reproduction

After a `NOT_GAMING` check, run from the graphics worktree with the Python standard library.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_subsets.py $exe $dump
python -B staged/graphics/test_hunt_subsets.py -v
```

## Not verified

The active mode and live cell records are unavailable. The audit does not establish a water rendering defect, an uninitialized read during play, a missing actor, incorrect shading or any fix. File counts exclude runtime conversion and object updates.

## Assumptions

A candidate must preserve the mode-specific draw data, live chain order, water state and work-buffer limits together. Use the original view whenever those conditions are unknown. For Clint's later approved Play-Test, include a shoreline with an actor passing through the outer frame. Compare reflections, transparency, silhouettes and movement at equal image height. No config was applied. No rollback is needed.
