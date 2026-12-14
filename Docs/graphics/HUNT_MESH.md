# Map geometry and grid membership

## Verified

**All 206,344 stored triangle-to-cell links match independent XZ overlap checks.** This includes 94,337 links in each hunt and 17,670 in the gallery. Both hunts have identical decoded six-float vertex records, triangle vertex indices and ordered cell lists. Materials, layers and scene objects were excluded from that equality check.

The [read-only reader](../../staged/graphics/hunt_mesh.py) checks exact SHA-256 digests for the supplied three maps. Its command line returns statistics only. No geometry, game files or executable are written. The goal is to distinguish skipped columns in the [pitch diagnostic](HUNT_PITCH.md) from potentially missing triangles. Some triangles appear in multiple cells. The [subset study](HUNT_SUBSETS.md) adds type 15 names, type 23 layer IDs and the two parser modes.

| Field | Each hunt | Gallery |
|---|---:|---:|
| Grid size and raw step | 64×64 at 16 | 32×32 at 4 |
| Vertex records | 22,598 | 4,889 |
| Triangles | 43,806 | 7,789 |
| Triangles linked to one or more cells | 36,979 | 7,789 |
| Triangles linked to multiple cells | 31,018 | 4,846 |
| Nonempty cells | 3,981 | 784 |
| Y range of vertices in linked triangles | 29.979–272.270 | 2.590–27.292 |
| Cell lists with a vertex range greater than one raw step | 1,133 | 360 |

For each triangle, project the first and third coordinates onto the horizontal plane. Divide by the header step. Use the [closed-cell separating axis test](../../staged/graphics/hunt_view.py) against the bounded grid, then compare the resulting cell set with the inverted file lists. This matched every triangle, including the 6,827 per hunt with no in-grid contact. The second coordinate is consistent with the Y axis in the camera math. Height ranges include full triangles extending beyond the cell and may overestimate local relief. The table gives no camera-relative height limit.

### Layout notes for ENGINE

The existing [native reader](../../Native/assets.hpp) covers the start of the map. These notes are for a separate geometry review. Decimal offsets below are file offsets. Code addresses are preferred hex VAs in the private build from [the camera trace](HUNT_PITCH.md).

| Map | Type 16 header | Type 18 header | Type 23 header |
|---|---:|---:|---:|
| cretaceous13.zon | 36586 | 578948 | 965191 |
| cretaceous24.zon | 36598 | 578960 | 965106 |
| trophy_gallery.ZON | 11928 | 129274 | 202608 |

- **Dispatch.** Loader 00531A2B–00531A94 reads two bytes and a little-endian dword, then switches via 00534904 on the first byte minus one. The second byte is zero in the reviewed sections. Start only at the pinned offsets above. A generic length walk from the start fails on these files.
- **Type 16.** 00532CF7–00532D67 reads the dword count at payload start, allocates count × 24 bytes and reads them into map +400CC. Use six floats per record. The first three give the validated horizontal coordinates X and Z with Y between them. The remaining three are preserved in memory without assigning semantics.
- **Type 18.** 0053310B–0053321F reads a dword followed by lists in X outer, Z inner order. The dword equals width × height. Each list has a u16 count and that many u32 face IDs. The engine computes Z × width + X for its 48-byte cell records at +400C4, with count and pointer at record +2A and +2C.
- **Transition.** Skip types 20 and 21 by their recorded lengths. Type 22 reports zero length yet 005337D4 reads a dword count. All three maps have count zero, putting type 23 four bytes beyond the naive offset.
- **Type 23.** 00533AE3–00533F08 reads the face count, then two bytes and a u32 corner count per face. All observed faces have three corners. Each corner carries a u32 vertex index plus three bytes. A u8 layer count follows, then a u16 index and three nine-byte groups per layer. The reader keeps the indices and skips the groups. The declared section length exceeds remaining bytes. Count-based decoding consumes every face and leaves exactly one byte, 02. The reader rejects other trailers and malformed indices.
- **Integrity checks.** All lists are duplicate-free. Four synthetic tests cover file order on a rectangular grid, short and duplicate lists, layered records, unknown vertices, shared triangles and out-of-grid geometry. The full scans also verify every stored and every predicted link.

After the lane lock reports `NOT_GAMING`, run from the lane root with the Python standard library.

```powershell
python -B staged/graphics/hunt_mesh.py 'H:\Primal Prey Recomp\Primal Prey\Home\maps'
python -B staged/graphics/test_hunt_mesh.py -v
```

## Not verified

The reader only describes these three revisions. Triangle membership does not prove which faces are submitted, hidden, back-facing or occluded. The renderer may use additional passes, bounds or detail levels. No relationship between PlayerStart Y and eye height is assumed. There was no game launch, visual change, live capture or install.

## Assumptions

Treat each linked face as a candidate for visibility from **any** cell that references it. Check tilted near, far and side planes before calling it a geometric gap. Keep material and actor checks separate. The tool has no apply or rollback step.
