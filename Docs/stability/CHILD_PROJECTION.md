# Triangle 608 · which record supplies the projection dimensions?

## Verified

**The projection scale follows the current record. The clip limit follows the root.** This distinction changes how to interpret the 64 × 64 surface in the [producer notes](VERTEX_PRODUCER.md). The following results are from the [pinned Mac image](CLIP_IMAGE.md). The virtual targets are static table matches. Addresses and offsets are hex.

### Building the list

- At `0050A813–46` the code starts with −1 and searches records from index **zero**. It compares each key at record +6C with the current requested key from the array at +74. The stride is 230. The first matching ordinal replaces −1. At `0050A9F2–AA03` the low 16 bits go into the list at +7C. **Zero can mean the first record.** The no-match value is FFFF.
- For a match, `0050AA1C–3C` writes −2 to the selected child's status location and to child +94. The status address depends on the type at +10. The later root path at `0050AAAF–CE` selects the corresponding location and requires −1. A child retaining −2 skips this root path.
- At `0050AB4C–60` the selected root receives the table size at +228 and +22C. It is the record pushed at `0050ABA0`. The image table at `005FCE24` begins 64, 32, 16, 8 decimal. The [initializer review](VERTEX_PRODUCER.md) identifies the first three surface classes.

### Three consumers of the list

| Pass | Child condition in this image |
| --- | --- |
| Prepass, slot +284 → 00512BB0 | `00512DBC/BF` skips signed IDs ≤ 0. `00512DDB/DD` skips the current record. |
| Count, +288 → 005124E0 | `00512524/27` and `00512543/45` apply the same exclusions. |
| Emit, +28C → 00512570 | `0051286B/6F` skips FFFF. The remaining ID is sign extended and multiplied by 230 hex. The code pushes the resulting record address at `005128AA` and calls +28C. |

The resolver gives a concrete interpretation to ID zero. The recorded totals still argue against a simple extra positive-size child visited only in emission. Under stable nonnegative counts, adding it would make the produced point count exceed the counted 372. A normal positive ID can reach **all three** passes while still using separate dimensions.

### The two inputs to the rasterizer

1. **Clip limit.** `00512A0F–2A` sends root +22C and +228 to renderer slots +18 and +1C. Table `005C56A4` maps those slots to `00529F70` and `00529FA0`. The setters store twice the dimension minus one at +4024 and +4028. The loop at `00529943–6B` also tests the renderer's two dimensions against 64 before the gather.
2. **Point scale.** `00512570–86` leaves the first argument at ESP+24 after locals and saves. `00512670/78` and `00512699/9D` reload it and use signed FILD from **that record's** +22C for X and +228 for Y. The scale getters each return 2.0. The code subtracts 1.0 from the dimension and multiplies by the scale and clamped component. X is spilled to binary32 at `00512692`. Y stays on the x87 stack before conversion. The two calls through `0059B058` resolve to the `MSVCRT.dll` import `_ftol` at `005C07E0`. Both point stores use the 32 bits in EAX.
3. **Recursion.** `00512871–AB` forwards the matrix argument from ESP+38, the two cursor pointers and the shared allocation pointers. It substitutes the child as the first argument. No parent dimension copy occurs in this sequence. A surviving matrix pointer or root descriptor alone cannot prove a child's scale.

### Arithmetic controls

Run `~/.local/re-venv/bin/python -B Docs/stability/clip_projection.py` and the [unit suite](CLIP_IMAGE.md). The [calculation](clip_projection.py) uses the image's binary32 upper clamp and exact rational products.

| Root size | Upper X | Child sizes among 64, 32, 16 that can reach upper with low X = 1 |
| ---: | ---: | --- |
| 64 | 127 | None |
| 32 | 63 | 64 |
| 16 | 31 | 64 and 32 |

All three child sizes give maximum truncated X of 124, 61 and 29 respectively. Even using 64 on a smaller root would leave all six incident words unexplained. A zero dimension gives a scaled value between about −1.98 and zero. It also fails to reproduce the magnitudes.

**Can a nonnegative product ever account for the negative X₃?** Only with a further change to the earlier in-range conversion assumption. A numerical counterexample uses a synthetic dimension of 1,100,566,783 for both axes. I fitted this value by searching upward from 1,100,000,000 and rounding each unsigned target divided by twice (dimension − 1) to binary32. With the X spill, exact Y products, truncation to a wide integer and retention of its low 32 bits, all six words match. X₃ before narrowing is 2,149,720,320. Its low word reads as −2,145,246,976 signed. Only that component exceeds signed range. At dimension 64 the same synthetic components give ordinary points.

This is an existence test using fitted inputs. It shows why the sign change alone cannot distinguish an extreme producer scale from a gather error. It provides **no estimate** of any actual dimension. The image identifies the imported function and store width. It does not supply the loaded runtime's implementation or precision state.

## Not verified

No capture here establishes that a child supplied triangle 608, that its fields were stale or uninitialized, that ID zero occurred, or that any conversion exceeded signed range. Other initialization, prior use or copies outside these sequences can supply valid dimensions. The [nested conversion residue](VERTEX_PRODUCER.md) does not associate a particular face with that call. No gameplay or visual change was tested.

## Assumptions

For the next available evidence, identify the emitting record and its vertex cursor range. Compare **its** +22C/+228 and the root's fields with the renderer's +4024/+4028. Join the three submitted indices to their point pairs and the stack copy. In-range matching extreme points would prioritize the child's signed dimensions and pre-conversion values. Bad indices or mismatched copies would prioritize the face and gather path. Keep the two questions separate from the [confirmed adjacent-slot read](CLIP_IMAGE.md).
