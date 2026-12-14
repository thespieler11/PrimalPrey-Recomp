# December vertex producer and limits of the dump

## Verified

**All six signed components entering the triangle helper are outside the expected range.** Triangle 608 is within the submitted triangle count. Its three vertex indices are unavailable. The evidence narrows the failure to the data consumed by the shadow rasterizer, without identifying which write or lookup supplied the bad words.

Reproduce from this lane with `python -B incident.py --lab "H:\Primal Prey Recomp\Lab"`. The tool checks the pinned dump and image, frame layout, candidate tables, memory coverage and lower-clip replay. Addresses below are hexadecimal virtual addresses for this build. The code outside the captured instruction window comes from the verified archive. Names describe observed operations.

### Call path and producer

Read top to bottom. The producer returns **before** the triangle loop starts. It cannot appear as a live parent of the crashing call. The [active return slots](../../TRIAGE.md) and the static call sites complement each other.

| Stage | Evidence in the EXE and dump |
| --- | --- |
| Shadow surface setup | Table 005C4AE4 slot +278 → 004F7650. At 004F7694 the initializer uses `Generic_Shadow.stx` with the size table 005FCE24 and receiver +4729C. This is setup evidence, outside the live stack. |
| Surface selection | 0050A660 → call 0050ABA3, slot +25C → 00512E30. Uses the same size and surface tables. The three words at 001AFBBC equal global 005FCE08, a direction of roughly (0, 0.7071, −0.7071). The frame at 001AFB30 contains two finite XYZ triples repeated at 001AFB48. |
| Projection matrix | 00513087, slot +268 → 005115E0. At 005119B7–00511A74 it copies 16 words to object +DC. At 0051318A–9A that address is passed through slot +274 to 005128D0. Its surviving arguments at 001AFB08 and 001AFB14 give 0E8B78D4 and 0E8B79B0, exactly +DC. |
| Count and allocate | 00512A46, slot +288 → 005124E0 totals counts. 00512A4C–6F requests 8 bytes per point and 12 per triangle. Caller ESP after allocation is 001AF850. |
| Build projected points | 00512A9B, slot +28C → **00512570**. Reads XYZ from a 24-byte stream at renderer +47364, indexed by object +98 and vertex ordinal. 005125CA–F9 forms the first two affine components from the matrix columns and translation. 005125FD–00512665 limits each component. 005126B3/C4 call the MSVCRT `_ftol` thunk at 0059B058. 005126C1/D3 store two integers per point. |
| Build triangle records | 00512781–0051281B selects faces, reads three signed 16-bit indices from 36-byte records, adds the vertex cursor and stores three 32-bit indices. 00512838–55 advances the cursors. 005128AB can recurse through +28C. |
| Bind and consume | 00512AAF/C0, rasterizer slots +20/+24 → 00529F10/30, store point pointer/count at +403C/+4040 and index pointer/count at +4044/+4048. 00512AE9, slot +28 → 00529933. 00529A09–5D gathers indexed pairs and closes the triangle with the first pair again. No check against +4040 appears in that gather. |
| Active failure | 00529A60 → 00529457 → 00528E70 → 00528CB0. The second edge crosses zero. The upper clip takes the saved triangle ordinal as an address and faults at 00528DCA. |

Indirect targets above are static matches to the receiver tables, including 005C56A4 saved at 001AF814. The count routine skips child IDs ≤0 and self at 00512524/43. The producer tests against −1 at 0051286B. These different conditions merit comparison **only if** the actual child list is recovered. The surviving counts provide no evidence of excess emission.

### Cross-check with ENGINE

ENGINE's `fdb0c83` links the outer frame to hunt rendering. Independently checked return 0041CC34 at 001AFBD0 and parser pointer 0F680048 at 001AFC98 against 001AF810. The two archive table locators lead to captured type names **SD3D6Parser** and **CTex2XAARen**. Both parser rectangles at 001AFC9C and 001AFC70 are (0,0,1152,864). They support the game resolution request. The 64 × 64 ARGB4444 texture is a separate surface. Neither rectangle establishes physical output mode. ENGINE's 0–124 interval assumes ordinary truncation. The bound check below also admits 125 to test rounding sensitivity.

### Surviving values and absent ranges

| Recovered at | Meaning from frame layout | Value |
| --- | --- | --- |
| 001AF80C | EDI saved by 00529933, candidate point allocation | 0EC59348 |
| 001AF860 / 64 / 68 | Emitted triangles / allocated points / allocated triangles | 628 / 372 / 632 decimal |
| 001AF86C / 70 | Spilled triangle allocation / produced points | 0EB75020 / 372 decimal |
| 001AF840 | Triangle byte offset | 1C80 = 608 × 12 |
| 001AF888 | Surface descriptor | Size 124, 64 × 64, pitch 128, 16-bit masks |
| 001AF7A8 | Reused point scratch | (25,74), (34,75), (26,74), (25,74). Ownership by a particular earlier triangle is unknown. |

One additional corroboration comes from **stale stack storage**. Two producer invocations each consume six arguments, one return word, 16 local bytes and four saves. The next call return would land at 001AF850 − 2 × 60 − 4 = 001AF7D4 (sizes in decimal). That slot contains 005126C9, the return from the second conversion. Words at 001AF7E0/E4 match the parent vertex cursor address 001AF870 and triangle allocation 0EB75020. This supports a nested producer call. It cannot identify which object contributed triangle 608.

All 1,556 memory descriptors were checked for **any overlap**. Zero bytes cover each of the following.

| Range inclusive | Missing evidence |
| --- | --- |
| 0EC59348–0EC59EE7 | 372 projected pairs |
| 0EB75020–0EB76DBF | 632 triangle slots, including record 608 at 0EB76CA0–0EB76CAB |
| 0E8B79B0–0E8B79EF | Projection matrix |
| 0F6C73AC–0F6C73AF | Renderer source-stream pointer |
| 1159D310–115A1363 | Rasterizer instance, live table, limits and buffer fields |

### Additional checks for the existing December dump

The extended [incident reader](../../incident.py) can test three independent groups of stack words on EVE with the same command above. **These are predicted slots, not additional recovered values.** The Mac check used synthetic frames and the private image. Capstone and Ghidra agreed on instruction starts in the 264-instruction root routine, 91-instruction fill routine and 104-instruction root scan.

The caller at 001AF850 plus 2B4 reaches return slot 001AFB04. After the return word and four arguments, 001AFB18 is the saved EDI of 00512E30. The routine saves three registers and reserves 3C bytes. Its temporary EBP push at 00512EBC is balanced at 00513045. The outer return at 001AFB60 plus one word and five arguments places the scan's ESP at 001AFB78. Require the recorded returns at 001AFB60 and 001AFBC8 for both active-frame checks.

| Candidate | Cross-check before reporting |
| --- | --- |
| Root ordinal and record array base | Saved EBX at 001AFB20 must agree with 001AF844 and 001AFB08. Ordinal 001AFB88 must be below 80 and multiplied by 230 hex must equal byte offset 001AFB98. Subtract that offset from the root pointer. **Do not use 001AFB64**. The original first argument is overwritten at 00513058 and reused for a float. |
| Surface slot and class | Saved EDI at 001AFB18 must agree with argument five at 001AFB74 and be below 56. Saved ESI at 001AFB1C must be 3C hex times that slot. Compare local 001AFB9C with the image thresholds at 005FCE40. Slots 0–7, 8–23 and 24–55 predict 64, 32 and 16 respectively under unchanged tables. This is independent of the descriptor. |
| Parent's child-list position | The stale conversion return at 001AF7D4 is followed by saved EDI, ESI, EBP and EBX. Require ESI at 001AF7DC to match the face cursor address 001AF860, EBP to match 001AF870 and EBX to match the triangle allocation. EDI at 001AF7D8 counts list positions at 00512842 and 005128B5. The resolved ID is in AX before the recursive call. The two numbers need not agree. |

Why consider the stale saves? The polygon buffer starts at 001AF7A8. For [earlier faces returning without upper copies](CLIP_REPLAY.md#a-necessary-test-for-earlier-submitted-faces), rejected edges append zero points. Other edges append one, plus a second only for a lower clip in strictly increasing X order (00528D95–98). At most two edges of a closed triangle strictly increase. Five points plus the closing copy at 00528FBD–CA occupy at most 48 bytes, ending at 001AF7D7 inclusive. This **can** overwrite the old conversion return but stops before saved EDI. The fill's explicit scalar locals above the polygon begin at 001AF7E8. The former child receiver local at 001AF7F0 is reused by 0052950E and is excluded.

The reader omits groups with missing or inconsistent words. A matching stale save can describe a different invocation than the conversion return. None of these matches alone assigns face 608 to a record. No additional file transfer is needed.

### Mac follow-up on recursive dimensions

The [image follow-up](CHILD_PROJECTION.md) traces the child list back to a zero-based lookup and distinguishes two dimension sources. The limit is set from the root, while each producer invocation loads signed dimensions from its own record. Apply the numeric bound below only when the emitting record has the assumed dimensions. Inspect the emitting record alongside the indices if evidence becomes available.

### Numeric check

Both scale getters at 00529F50/60 load 2.0 from 005C1630. The candidate producer scales by dimension minus 1.0 and clamps the normalized value to about 0.99. For 64 × 64 this gives at most about 124.74 before ordinary conversion. Even allowing rounding up to 125 leaves every component outside the range. The setter at 00529F70 would set the first clip limit to 127 for 64. Its actual stored value is missing.

The initializer at 004F786D–7B advances by 3C hex until B4, selecting three sizes from 005FCE24. I checked every ordered pair of first coordinates from zero through the rounded-up maximum under the candidate 2× path. The helper rejects both endpoints beyond one boundary and enters the upper branch on equality or above. **Zero of 20,806 normal pairs** reach that branch. The observed second edge reaches it for all three sizes. These are arithmetic checks, not game runs.

| Size | Conservative range | Upper limit | Ordered pairs |
| ---: | ---: | ---: | ---: |
| 64 | 0–125 | 127 | 15,876 |
| 32 | 0–62 | 63 | 3,969 |
| 16 | 0–30 | 31 | 961 |

| Stack pair | Signed integers consumed | Same bits viewed as float32 for diagnosis only |
| --- | --- | --- |
| 001AF818 | 2141009408, 1099106944 | NaN, 16.3801 |
| 001AF820 | 2134287104, 1081390848 | 2.42766 × 10³⁸, 3.82367 |
| 001AF828 | −2145246976, 1109699328 | −3.13425 × 10⁻³⁹, 41.1670 |

The first pair repeats at 001AF830. The integer helper does no floating-point reinterpretation. The NaN bit pattern alone cannot establish a NaN in the source. The clamp's first x87 comparison tests C0 and selects zero on unordered under normal masked behavior. No repeated conventional debug fill word appears in the six components. Neither observation excludes stale storage. The exception context's floating-point save area is filled with AA. The separate thread context has a different instruction pointer, so its floating-point state cannot describe the producer at conversion time.

### Mac follow-up on the three gather addresses

Run `~/.local/re-venv/bin/python -B Docs/stability/clip_gather.py` from the worktree. [This check](clip_gather.py) combines the candidate bases above with the [Mac image](CLIP_IMAGE.md). It does not read the missing allocations.

- At `005127B6`, `005127D7` and `005127F8`, MOVSX reads signed 16-bit local indices. Each receives the current point cursor before the 32-bit record store. At `00529A09–5D` the gather doubles each index and applies a ×4 address scale, reading X and Y at offsets 0 and 4. It copies the first point twice to close the triangle.
- Allow **every** signed 16-bit local index, even an invalid one. With a cursor in [0,372] and unchanged emitted words, the resulting index range is [−32768,33139]. From the candidate point base the entire eight-byte reads fit within `0EC19348–0EC99EE7`. Even the end of the candidate face allocation, `0EB76DBF`, is below that interval. Reading face 608 itself as a point would require index −115925. A local face index error alone cannot redirect this gather into that face allocation under these assumptions.
- Independently assume all 372 projected pairs are intact, with every component in [0,125]. Each little-endian word can have a nonzero low byte only. For each observed pair the checker tried all 2,983 byte offsets that overlap the allocation, from −7 through 2,975, allowing any value outside it. It also counted the fewest changed bytes needed for a fully contained match at each alignment.

| Observed pair | Aligned | Offset 1 | Offset 2 | Offset 3 | Most bytes that could overlap intact data |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 7 | 6 | 7 | 5 | 1 of 8 |
| 2 | 6 | 5 | 4 | 6 | 1 of 8 |
| 3 | 6 | 5 | 4 | 5 | 1 of 8 |

**Implication.** A stride or byte alignment change that stays inside ordinary point data cannot produce even one of the three pairs. The actual gather uses eight-byte steps. If the base is correct, all points are ordinary, copies are unchanged and indices alone explain the incident, **all three indices must be distinct and outside [0,372)**. Even one in-range index would defeat that combined explanation. This does not imply the array was ordinary. Extreme projected points, changed words, a different base or other storage beyond the candidate array remain possible. A modified 32-bit index after emission would also invalidate the signed-source range calculation.

### Offline model and count cross-check

Run `python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"`. The [audit](model_counts.py) verifies all 113 archived SSM hashes against the manifest. Under the candidate SSMO layout (counts at offsets 8 and 10, signed index triples starting at byte 22 every 36 bytes), zero of 84,486 index words fall outside their own model's vertex range. The 29 animal files including trophies account for 18,609 of 28,162 candidate faces.

No set of one to three header count pairs sums to the observed capacities of 372 points and 632 triangles, even allowing repeats. Seven distinct four-entry size combinations sum to those capacities. None includes an animal header size. This is a bounded arithmetic test only. It ignores runtime filtering, mesh conversion, other asset containers, larger groups and actual allowable attachments. A header match would not identify the rendered actor.

**Mac follow-up.** The [model loader trace](MODEL_REMAP.md) confirms the face layout on the raw SSMO path and identifies a vertex merge and optional PreShell duplication before use. The counts above are historical header-only results. The revised audit also predicts counts after these transformations. No real archive was available for that second comparison on the Mac.

The point cursor ended exactly at capacity. If counts were stable and nonnegative across both traversals, an extra positive-size child solely in the second pass would have exceeded that capacity. That simple explanation fits poorly. Four unfilled face slots are consistent with face filtering. They occur after submitted records if the cursor advanced normally. Record 608 is **inside** the emitted region, so those four unused slots alone do not explain it.

## Not verified

No actual face record, source XYZ, matrix, active actor identity, camera transition or live shadow flag was captured. The inferred disk format has no verified one-to-one mapping to the renderer's buffers. No evidence ties the failure to a particular animal. The stack provides no positive evidence of a camera or focus handler as the immediate producer. An earlier state transition remains possible.

## Assumptions

**Leading explanation** — the gather consumed data outside the normal projected-point contract. The [current ranking](DECEMBER_CAUSE.md#confidence-and-falsifiers) favors extreme child dimensions with low confidence. Check the indices and binding first because they are the smallest discriminator. An ordinary large world position alone should be clipped by the producer. A different live dispatch, dimensions, scale or floating-point conversion could invalidate the bound. There is stronger evidence for a shadow texture pass than for a specific actor toggle. The independent bad pointer read in the upper clip explains the immediate exception.

For a future matching dump, recover the three record indices first. Compare each against the produced vertex count, then compare those pairs with the stack copies. An invalid index identifies an addressing problem. In-range, matching bad pairs move the investigation to projection or later writes. In-range, sane pairs require checking intervening writes, changed bases and capture timing. Preserve the live receiver tables, object +DC, source vertices, producer outputs and child counts to distinguish these cases. Keep the evidence local. No capture settings or patches were applied.
