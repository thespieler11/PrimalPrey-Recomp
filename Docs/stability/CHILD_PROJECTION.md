# Triangle 608 · which record supplies the projection dimensions?

## Verified

**The projection scale follows the current record. The clip limit follows the root.** This distinction changes how to interpret the 64 × 64 surface in the [producer notes](VERTEX_PRODUCER.md). The following results are from the [pinned Mac image](CLIP_IMAGE.md). The virtual targets are static table matches. Addresses and offsets are hex.

### Building the list

- At `0050A813–46` the code starts with −1 and searches records from index **zero**. It compares each key at record +6C with the current requested key from the array at +74. The stride is 230. The first matching ordinal replaces −1. At `0050A9F2–AA03` the low 16 bits go into the list at +7C. **Zero can mean the first record.** The no-match value is FFFF.
- For a match, `0050AA1C–3C` writes −2 to the selected child's status location and to child +94. The status address depends on the type at +10. The later root path at `0050AAAF–CE` selects the corresponding location and requires −1. A child retaining −2 skips this root path.
- At `0050AB4C–60` the selected root receives the table size at +228 and +22C. It is the record pushed at `0050ABA0`. The image table at `005FCE24` begins 64, 32, 16, 8 decimal. The [initializer review](VERTEX_PRODUCER.md) identifies the first three surface classes.

### What writes the dimensions before recursion?

**The allocation paths initialize status, and the append path fills the source fields. Neither reviewed sequence supplies dimensions for a new child.** Run [the image checker](CLIP_IMAGE.md) with `--trace` for the relevant windows. Capstone and Ghidra agreed on all 13 constructor and 156 gate/append instruction starts. Offsets in the table are inclusive and hexadecimal.

| Stage | What the image shows |
| --- | --- |
| Allocate | `004F3630–369F` and `0050D24C–D2BA` request AF04 bytes through `0059AACE` (MFC42 ordinal 823). The first four bytes hold 50 hex. The remaining AF00 bytes fit 80 records of 230 hex. Both paths publish the address after the count at receiver +47294. |
| Construct | `0059B21E–37` calls the supplied routine with the current record in ECX and advances by the stride. The routine at `00513CA0–E2` writes +78..+8B and +20C..+21F only. After construction the loops advance by 230 **before** storing −1 at displacement −19C, selecting +94 of each record. |
| Reset | The path to the recorded outer return calls `004FE420` at `0050A2BC`, then reaches the shadow pass call at `0050A2F1` after intervening work. The reset zeroes eight receiver counters including +47330. It does not clear the array. |
| Append | `00502E11–1A` skips the append when the signed count is already 80 or more. `00502E20–00503072` builds the record at base + count × 230. The indexed stores cover +00..+11, +14..+77 and +98..+9B, including a 16-dword forward copy starting at +14. The last store increments the receiver count. |
| Select | Child resolution marks status −2 before the root scan. Only the root path through `0050AB53/60` writes the two sizes here. The recursive projection reads the child's final eight bytes, +228..+22F. |

[Store coverage](clip_records.py) counts 40 constructor bytes and 122 append bytes. The checker uses the manually reviewed register roles for these two straight-line blocks. It checks the forward copy separately and excludes the receiver count. It does not track aliases across calls.

There are two different histories to investigate. A reused slot last sized by a normal root could retain 16, 32 or 64. This could affect clipping on a smaller parent but fails the six-word magnitude test below. A slot never sized as a root has no dimension guarantee from these sequences. Zero-filled storage also fails the magnitude test. The imported allocator, any other initialization and the slot's previous occupants are unknown. **This is a gap in the observed initialization path, not proof of a bad runtime value.**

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

### How large would the dimensions have to be?

[The inverse check](clip_inverse.py) starts from the six recorded words. Each row below requires one dimension to produce all three values on its axis. It permits different dimensions on the other axis and different clamped binary32 components at each vertex. It assumes the 2× scale, truncation to a wide integer and retention of the low dword. Run `~/.local/re-venv/bin/python -B Docs/stability/clip_inverse.py` from the worktree root.

| Product model | Axis | Smallest positive dimension fitting all three | Negative dimension closest to zero fitting all three |
| --- | --- | ---: | ---: |
| Exact before the X spill | X | 1,085,717,260 | −1,091,252,547 |
| Exact before the X spill | Y | 561,150,376 | −1,625,095,766 |
| 24-bit significand for the subtraction and products | X | 1,085,717,314 | −1,091,252,544 |
| 24-bit significand for the subtraction and products | Y | 560,454,178 | No fit |

**Both dimension words must be extreme** for a common-record explanation under either model. One extreme dimension plus one ordinary dimension cannot explain these pairs. A magnitude beyond the threshold is necessary but may still miss the required rounding intervals. For particular signed fields use `fit(0, x_dimension, single)` and `fit(1, y_dimension, single)` from the script. A return of `None` excludes that axis under the selected model. Under 24-bit precision a negative Y scale would need the first output to be −3,195,860,352 before narrowing. At that magnitude the spacing is 256 and the required magnitude leaves remainder 128. No such rounded product exists.

**Method.** The largest magnitude after scaling and clamping is below 2³². Each nonzero output therefore has only one possible pre-narrowing integer for each sign. Every required magnitude exceeds 2³⁰ by more than a rounding step. Even at maximum scale all candidate inputs must exceed ¼. Binary32 inputs from ¼ through the clamp are multiples of 2⁻²⁵, with even numerators from ½ upward. For each target the checker intersects this grid with the product interval. It includes halfway endpoints only for even significands. For unspilled exact Y it uses the half-open truncation interval on absolute values. The dimension search starts at the clamp bound, backing up half the largest scale spacing for the 24-bit model. It tests consecutive magnitudes through the first joint fit.

The tests forward-evaluate every reported fit using rational arithmetic. An independent binary search of binary32 input bit patterns checked the next smaller magnitudes and 428 combinations of axis, model and candidate dimension. These are arithmetic exclusions, not estimates of the actual fields.

### Can the original stack bound every possible child?

The resolver leaves a queue extent **in the active caller**, even if the parser is missing. This gives the [incident reader](../../incident.py) a second way to test the one-child scale explanation. Capstone and headless Ghidra agreed on all 311 instructions from 0050A660 to just before 0050AA89. P-code confirms three stack stores. With scan ESP = 001AFB78 the [root frame checks](VERTEX_PRODUCER.md#additional-checks-for-the-existing-december-dump) supply ordinal r and candidate array base B.

| Stack word | Origin and conditional meaning |
| --- | --- |
| **001AFB94** | 0050A7BE starts the byte offset at zero. At 0050AA68–83 each record advances it by 230 hex, stores it at ESP+1C and tests the incremented ordinal against parser+47330. Divide the last offset by 230 hex with no remainder. Require r < count ≤ 80. |
| **001AFB8C / 001AFB90** | For a positive request count, 0050A84F/58 and 0050A8A2/A8 save the **addresses of fields** C+80 and C+7C respectively. The lower stack slot should contain C+7C. Require the second address exactly four higher and C = B + 230 hex × j for a queued j. These are neither a child ID nor the list itself. |
| **001AFBAC** | **Do not use as a final request ordinal.** At 0050A85C this is the old list length. A later record with an old allocation can overwrite it at 0050A7DC, where a push moves ESP+38 back to the original ESP+34. |

The empty-list branch at 0050A803 bypasses both field-address stores. Thus **if any record requested children**, j identifies the last such record, including requests that never matched. If none did, both addresses can be stale. The root scan reuses +10, +20, +24 and +28, leaving the three useful slots untouched by direct stores before the call. The reader tests these implications without following the saved field pointers.

- If the nested conversion belongs to this root, j cannot precede r. If j = r = 0, every other record has no requests. In that case the last direct child's saved list position of zero at 001AF7D8 would imply exactly **two visits** including the root, provided the save belongs to this invocation. Later unresolved requests cause no calls. A positive position alone cannot count successful matches.
- Under stable finite traversal and valid local IDs, a contributing child cannot be the root or ID zero. Revisiting the root would recurse again. Skipping ID zero during count would break the reported point equality for any positive contribution. With just two records and r = 0, **only ID 1** remains. Its Y and X words would be at **0E8B7D2C and 0E8B7D30** respectively. These absolute addresses apply only under that condition.
- For all positive nonroot IDs the reader checks any captured dimension words against [the six inverse intervals](clip_inverse.py), separately under both arithmetic models. One impossible axis suffices to eliminate a record. A missing axis with a compatible partner remains unresolved. Missing heap data never counts as elimination. If a parser cell or allocation count word contradicts the inferred extent, the reader suppresses the test. Even a full fit cannot establish which record was visited.

### Can the root have requested more than one child?

**A zero at 001AFBA4 or an incompatible field address at 001AFBA8 rules out a second root request under the reviewed reset and allocation path.** These are two more locals in the active resolver frame. Neither value needs to be followed. This test works even if the saved list position at 001AF7D8 is unavailable.

| Relative to scan ESP 001AFB78 | What a second request must leave |
| --- | --- |
| +30 at 001AFBA8 | The address of the capacity field of the last record with at least two requests. For the root at 0E8B78D4 this would be **0E8B7958**. A later such record adds a positive multiple of 230 hex. |
| +2C at 001AFBA4 | A nonzero pointer from the last successful list growth. A single request uses a different allocation site. A nonzero value alone proves nothing. |

The resolver runs in increasing record order. At 0050A7C6–EE it frees the previous list if present, clears the pointer and resets capacity and length. The first request allocates one two-byte entry at 0050A8B1–E5. The code appends even when the requested key failed to resolve. On every subsequent request the existing pointer selects 0050A8EC. It saves C+84 at 0050A8F3. The second request needs two entries, exceeding the capacity of one. The resize branch pushes a byte count at 0050A986 before storing the allocation at **[ESP+30]** at 0050A996. That push makes this the original **+2C**, distinct from the field address. After a second push, 0050A9D9/DD reload the field address and pointer from +38 and +34. Stores at 0050A9E8/EC publish the pointer and capacity.

The [image check](clip_image.py) tracks ESP over all 326 instructions from 0050A7B0 to 0050AC17 exclusive, including earlier root iterations, assuming ordinary caller cleanup and the root method's RET 14 hex. Ghidra P-code confirms the loads and stores. There are only two other direct writes to these slots. Both address +30. At 0050A872 the new length would have to be zero. At 0050A930 the old length would have to exceed the new one. Neither can occur while appending one entry at a time from zero with the queue's signed short request count. The unrelated cleanup at 0050A7DC writes +34.

The [reader](../../incident.py) bounds the last possible capacity field using up to 79 later records, tightening with the root ordinal, queue extent and last requester where available. If the last requester is the root, only 0E8B7958 could fit. A match can be stale. A mismatch or null growth result means at most one root request. With the [current nested conversion](MODEL_REMAP.md#a-four-byte-test-for-exactly-two-visits), the root needed one successful request and that one child made no further visit. Use the same two-visit archive subset. A positive saved child position would instead contradict the bound, so the reader withholds the inference. The [tests](test_clip_stack.py) simulate every four-record combination of 0, 1, 2, 5 and 6 requests with two initial spill patterns and three choices of upper bound. They also exercise missing slots and conflicting evidence.

## Not verified

The resolver stack words and child field coverage have not been read on the Mac. No capture here establishes that a child supplied triangle 608, that its fields were stale or uninitialized, that ID zero occurred, or that any conversion exceeded signed range. Other initialization, prior use or copies outside these sequences can supply valid dimensions. The [nested conversion residue](VERTEX_PRODUCER.md) does not associate a particular face with that call. No gameplay or visual change was tested.

## Assumptions

The growth test assumes an intact active scan frame, successful allocation, ordinary nonnegative lengths, unchanged request lists and no unrelated or aliased stores. For the next available evidence, identify the emitting record and its vertex cursor range. Compare **its** +22C/+228 and the root's fields with the renderer's +4024/+4028. Join the three submitted indices to their point pairs and the stack copy. In-range matching extreme points would prioritize the child's signed dimensions and pre-conversion values. Bad indices or mismatched copies would prioritize the face and gather path. Keep the two questions separate from the [confirmed adjacent-slot read](CLIP_IMAGE.md).
