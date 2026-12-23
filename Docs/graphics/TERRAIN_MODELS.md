# Terrain shading radii from tree models

**Preserve the file-to-engine axis change and the Normal group’s shared edge.** Both affect the distance test for terrain vertex shading. On EVE the reconstructed sabal radius at placement size 252 also exposed a rounding case that the earlier fixed-radius sweep missed.

## Verified

[The offline reader](../../staged/graphics/terrain_models.py) consumed all 14 local tree-folder SSMO v1 files, including 16 frames, and joined them to type 12 and 13 records in all three pinned maps. It checks an aggregate SHA-256 over lower-case filenames and file digests, the map hashes, instruction operands and the saved distance dispatch. It uses no game libraries. Map names are matched in memory against the known local catalog.

### Renderer path

| Preferred x86 address | Evidence used in the model |
|---|---|
| 004F2C99–2CD5, 0051DE40–DEF2 | Axis indices 1, 2, 0 and multipliers −1, +1, +1 transform file XYZ into (−Y, Z, X). The following calls process coincident vertices, optional shell geometry and frame data. No tree model has the PreShell tag. |
| 0051AD80–AD9F, 0051B132–B144, 0051BACC–BACF | The first group dword becomes group +4. Triangle +20 selects the group. Instance records copy those flags to +0. |
| 0051C5F8–C712, 0051C970–CA85, 0051CCD4–CCD6 | A group carrying mask 0x08 with two triangles supplies two common vertex IDs. The frame stores the length of their shared edge at group offset +24 with stride 40. Reversing the edge cannot change that length. |
| 0051D028–D103, 004F6311–635D | Group references retain the position ID and UVs in a 12-byte record. Mask 0x02 marks the referenced positions for the height calculation. Repeated UV references cannot increase a maximum. |
| 004F624E–6285, 00517840, 00517D20, 00517934 | The code looks up Normal by name, records its index, copies parser +A4 to instance +B8 and reads the first frame. |
| 004F6205, 004F63EB–6411, 004F646C–64CB | Height starts at zero. The largest eligible **engine Y** wins. Its scaled value goes into +472D8 after the direct-sprite entries. |
| 004F8849–886B, 004F889D–88AC | The primary choice and scale byte select the distance threshold for strict list admission. The multiply uses the double constant at 005C50A0. |

Use these operations in order for the reviewed models. The first frame is independent of the clip’s first key.

~~~
top      = max(0, eligible file Z coordinates)
divisor  = float32(length of the two Normal faces' common edge)
table    = float32(top × (parser scale / divisor))
radius   = float32(table × (size byte / 255))
~~~

The maximum file Y differs from the maximum file Z for every model. Thirteen models have a nonzero lowest eligible Z. Subtracting the bottom would change their extents. Seven Normal divisors are 1 and seven are approximately 1.008365. A second read of the source face lists and positions reproduced the maxima and divisors.

### Primary choices

Both hunts have identical size sets. Each table entry gives the inclusive allowed bytes. A comma separates disjoint runs. The table value is the modeled extent before byte scaling, in parser units at scale 16. These are possible choices across definitions, independent of random draws and placement frequency. Direct sprites are excluded.

| Model | Table | Hunts | Gallery |
|---|---:|---|---|
| araucaria | 1634.167 | 35–84, 191–254 | 75–89 |
| conifer | 2012.925 | 10–99, 125–254 | 50, 75–124 |
| Conifer_Cone | 15.365 | 191–254 | 75–249 |
| coral_cluster | 60.854 | 191–254 | — |
| coral_fan | 27.198 | 5–39, 191–254 | — |
| coral_red | 15.919 | 191–254 | — |
| cycad | 286.054 | 191–254 | 75–149 |
| equisite | 141.413 | 125–254 | 25–89 |
| Lilly_Blossom | 27.615 | 125–189, 191–254 | — |
| Lilly_pad | 7.465 | 125–189, 191–254 | — |
| metasequoia | 1203.315 | 191–254 | — |
| Mollusk_shell | 2.758 | 25–149 | — |
| sabal | 138.979 | 125–254 | 75–149 |
| todite | 159.436 | 191–254 | 25–124 |

### Cell search and distance precision

The [terrain study](TERRAIN_SHADE.md) places a single synthetic source at each eligible triangle's first corner and probes the other two. This run reuses its geometry and tests each reconstructed radius independently. Sorted distances allow strict comparisons for every size. A separate per-corner check finds changed membership even if a gain and a loss would cancel.

| Map | Model and size pairs | Radius exceeds cell side | Probes inside cell search | Outside search |
|---|---:|---:|---:|---:|
| Each hunt | 1,460 | 396 | 35,805 | 20,709 |
| Gallery | 556 | 195 | 13,614 | 1,020 |

The maximum hunt conifer radius is 2005.031. It exceeds every tested corner distance, yet 20,709 probes fail the independent cell search. Keep the ±50 cell search separate even when the table gives a much larger radius.

Only **sabal size 252** changed the membership of any list between the local SSE helper and the single-precision square-root control. Both hunts produced the same result. At radius 137.34422302246094, EVE’s refined estimate was 137.34420776367188 for the five cases below. The control rounded to the radius itself, which fails strict less-than. The admitted count changed from 19,043 to 19,048 per hunt. Three more distance changes were already excluded by the cell search.

| Zero-based face and corner | Squared distance | Vertex byte, SSE / control |
|---|---:|---:|
| 13015, 1 | 18863.435546875 | 250 / 255 |
| 13020, 1 | 18863.435546875 | 255 / 255 |
| 15460, 1 | 18863.43359375 | 255 / 255 |
| 17658, 2 | 18863.43359375 | 255 / 255 |
| 18068, 1 | 18863.435546875 | 250 / 255 |

Only the list distance changes in this comparison. Segment math stays fixed. An admitted source can still yield zero contribution. For these five probes, rounding each squared term and the partial sum to single precision left the squared distances unchanged. Rounding scale/divisor or size/255 to single precision left the radius unchanged. Using a single-precision reciprocal constant before multiplying by 252 instead raised the radius to 137.34423828125. That change would admit both estimates.

### Reproduce

The existing [SSE build instructions](TERRAIN_SHADE.md#reproduction) cover the optional helper. From the lane root use the following offline commands. Omit the native option for the square-root control alone. The [plot generator](../../staged/graphics/plot_terrain_models.py) uses local Pillow and Segoe UI. The ignored diagnostic contains numbers and size bars only.

~~~powershell
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
$gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { throw "Stop graphics work $gate" }
python -B staged/graphics/terrain_models.py $exe $dump --native
if ($LASTEXITCODE) { throw 'Model audit failed' }
if (-not (Test-Path Docs/graphics/samples/terrain-models.png)) {
    $gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
    if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { throw "Stop graphics work $gate" }
    python -B staged/graphics/plot_terrain_models.py $exe $dump
}
~~~

## Not verified

The incident data does not establish live object transforms, actual primary choices, random seeds, populated radius tables, per-vertex records or rendered colors. The sabal test is a numerical regression case. No in-game defect, visual improvement or need for a patch is established. No application or rollback is required.

## Assumptions

The model assumes the reviewed SSMO path, successful loading, no external overrides, a parser scale of 16 and unchanged group membership after coincident vertices are combined. It uses Python double intermediates with explicit single-precision stores. The reciprocal estimate is specific to the CPU and dispatch tested. The separate direct-sprite path still needs a check of the dimensions used for externalized textures.
