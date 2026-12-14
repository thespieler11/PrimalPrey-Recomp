# Testing the child scale from two matrix words

## Verified

The game explicitly selects 24-bit x87 arithmetic during initialization. This gives the [single-precision model](CHILD_PROJECTION.md#how-large-would-the-dimensions-have-to-be) a basis in the image. Under that model the six recorded words constrain **both translation components**, even without knowing the child, its dimensions or its input vertices.

### Which precision does the image request?

The first-use path at 0047094F checks bit zero at 0078EF00 and calls 0046F9B7 with ECX = 0078EFC8. The call at 0046FA4F goes to 00470C0B. It calls CPU detection at 005B8060, uses its result to select math routines at 005B8490, then calls 005BA320.

- The return path at 005B833D initializes the FPU, stores the control word, clears bits 8 and 9 with FCFF at 005B8349 and reloads it at 005B834E.
- At 005BA33A the sine table routine saves the incoming control word before resetting the FPU. At 005BA422/28 it clears those same bits in the saved word and reloads it. This chooses a 24-bit significand. The second mask leaves rounding control intact. The first reset supplies nearest-even rounding on the reviewed path.
- This occurs separately from the earlier CRT call through 0059B582 to the imported MSVCRT `_controlfp`. A startup default alone does not settle the precision during projection.

[Headless P-code](ghidra/ClipReview.java) confirms the mask, loads and two final floating additions. Ghidra grouped four WAIT prefixes with FNINIT or FNSTCW where Capstone decoded separate instructions. After accounting for those four splits, all 3,256 Ghidra starts across 41 blocks matched. This checks operand selection, without simulating x87 runtime state.

### Two more dwords if the point data matches

Only after the [first decision](DECEMBER_CAUSE.md#smallest-read-only-decision-on-eve), and only with matching coverage, use the matrix pointer at 001AFB14 = 0E8B79B0. Read **0E8B79E0 and 0E8B79E4** as little-endian binary32 translations Tx and Ty. On another occurrence derive the matrix from the validated frame. The producer adds these at 005125DC/F6. Recursion forwards the matrix unchanged. The archived December dump lacks these eight bytes.

| Dimension sign | Coarsest compatible grid for normalized inputs | Fitting rounded dimension minus one on that grid | Necessary translation interval |
| --- | --- | --- | --- |
| Positive X | 2⁻¹⁷ | 1416560896, 1416575232, 1835623040 | −128 < Tx < 129 |
| Negative X | 2⁻¹⁶ | −1303384832 | −256 < Tx < 257 |
| Positive Y | 2⁻¹⁵ | 611074944 | −512 < Ty < 513 |
| Negative Y | None | Already excluded by Y₁ spacing | None |

An out-of-interval value rejects that row. In particular **Tx ≤ −256 or Tx ≥ 257, or Ty ≤ −512 or Ty ≥ 513** rules out one unchanged emitter under this model. Values inside both intervals leave the question open. The listed scales apply only on the coarsest compatible grid. Finer grids admit many more. No scale here was recovered from memory.

### Why translation matters

Immediately before either final addition the running dot product has already been rounded to a 24-bit significand. Translation comes from a binary32 word. For a power of two B, any such operand of magnitude at least B is a multiple of B × 2⁻²³. If translation is at most −B or at least B+1, the other operand must also have magnitude at least B to yield a positive result below one. The sum then lies on that grid. Rounding cannot introduce finer bits. A larger result can still be clamped, so the check always permits the exact stored clamp separately. Zero fails all six words.

Run `~/.local/re-venv/bin/python -B Docs/stability/clip_grid.py`. The [checker](clip_grid.py) intersects the first output's rounding interval with every candidate grid input to enumerate rounded scales. For each scale it intersects the other two intervals with the grid and clamp. It checks the next coarser grid is empty, which excludes all coarser subsets, then forward-evaluates each fit. For example a positive X with B = 128 would require a 2⁻¹⁶ grid. That grid has no fit. An independent local C calculation scanned the 16,777,217 binary32 scales from 2²⁹ through 2³¹ for each row with a fit. It tried the floor and ceiling of each target-to-scale ratio on the given grid and the clamp. It returned the same five scales and zero coarser fits. No game code ran.

### Could both child fields have held the same value?

**If both Tx and Ty are outside (−8,9), the six incident words require different rounded scales under the 24-bit model.** The earlier separate tests permit some equal-looking cases. For example Tx = Ty = −8 allows 1,541 positive X scales and 6,280 positive Y scales on the permitted grids. The two sets are disjoint. This would exclude the same stale dword in both fields. Different stale dimensions remain possible. No such translation is claimed for December.

For a single rounded scale, negative Y is already impossible, so only a shared positive scale needs testing. The following are the least demanding pairs of grid resolutions. Each axis needs **at least** the listed number of fractional bits in the same row. As before, permit the upper clamp separately. Counts refer to rounded scales at that row, before testing actual positions.

| X bits | Y bits | Rounded scales |
| ---: | ---: | ---: |
| 17 | 24 | 2 |
| 18 | 23 | 1 |
| 19 | 22 | 1 |
| 21 | 21 | 6 |
| 22 | 17 | 1 |
| 24 | 16 | 1 |

The [grid calculation](clip_grid.py) enumerates X through 21 bits and Y through 17 bits. For each scale in their union, it finds the coarsest working grid on each axis from the exact rounding windows. The search permits steps of 2⁻²⁵ below one half, and enforces even numerators above it. Every combination outside those two searches has X ≥ 22 and Y ≥ 18, already covered by the verified 22/17 row. A separate local C forward scan over all 8,388,609 rounded positive magnitudes in [2³⁰,2³¹] returned the same six minimal pairs and counts. For each target it checked nearby binary32 inputs around the target divided by twice the magnitude, plus the clamp. Smaller magnitudes cannot reach X₃. The [reader](../../incident.py) applies the table to checked translations without repeating the scan.

**An eight-byte uniform fill is more restrictive.** I tested every byte from 00 through FF repeated across child +228 and +22C. None fit the [exact product model](CHILD_PROJECTION.md#how-large-would-the-dimensions-have-to-be) with the X spill. Under the 24-bit model, 32 bytes can fit before testing the translations. All need at least 22 X bits and 24 Y bits. Thus **Tx ≤ −4 or Tx ≥ 5, or Ty ≤ −1 or Ty ≥ 2**, excludes all 256 uniform fills under that model. The [independent test](test_clip_inverse.py) used binary32 input bisection and rational forward products for both models. The AA observed in the exception floating save area says nothing about the contents of these child fields.

### A much tighter check if face 607 is confirmed

If the [two counters and closure](DECEMBER_CAUSE.md#what-can-the-original-minidump-still-answer) assign the published scratch to 607, ask if **both faces** could have come from one unchanged scale. This requires the positive X row. A negative product would need to reach almost 2³² in magnitude to leave a small positive low word, beyond the clamp. The small X values 25 and 26 require normalized components below 2⁻²⁴. The small Y values 74 and 75 require components below 2⁻²³.

- For X, if Tx ≤ −1/128 or Tx ≥ 1/128 + 2⁻²⁴, the two operands have magnitudes at least 1/128. The input spacing is at least 2⁻³⁰. The minimum compatible positive scale after doubling exceeds 2.17 billion, so distinct products differ by more than 2.02. Rounding at 25–27 changes each by less than 0.000002. Two truncations cannot give 25 and 26.
- For Y, use Ty ≤ −1/64 or Ty ≥ 1/64 + 2⁻²³. The grid is at least 2⁻²⁹ and the doubled scale exceeds 1.12 billion. Distinct products differ by more than 2.08 before rounding. This excludes 74 and 75 together.

Either failed condition separates the two faces under the projection assumptions. A change of emitter is one explanation. Changed storage, indices or stale scratch could also break the premise.

### One conversion test can exclude both X dimension signs

**A conversion that saturates at signed 32-bit bounds or returns 80000000 hex on signed overflow cannot explain these X values from a single unchanged dimension.** This holds for either sign, even without choosing the x87 arithmetic precision. It does not address different emitters, changed points or bad indices.

The [producer](CHILD_PROJECTION.md#the-two-inputs-to-the-rasterizer) clamps each normalized X to [0,0.99 approximately], multiplies by one signed scale for the entire visit and spills X to binary32 at 00512692. At 005126AF it reloads that spill and at 005126B3 calls the conversion. A common scale cannot give both signs before narrowing. The clamp and signed dimension bound keep the magnitude below 2³², even allowing rounding. At the required magnitudes above 2³⁰ every binary32 value is already integral. Under the low-dword model, there is therefore **exactly one possible spill triple per sign**.

| Sign of X scale | Required numbers before conversion, in gather order | Required binary32 bits at 00512692 | Outside signed 32-bit range |
| --- | --- | --- | --- |
| Positive | 2,141,009,408 / 2,134,287,104 / 2,149,720,320 | 4EFF3A6C / 4EFE6D46 / 4F002221 | Third |
| Negative | −2,153,957,888 / −2,160,680,192 / −2,145,246,976 | CF0062CA / CF00C95D / CEFFBBBE | First and second |

Neither 80000000 nor 7FFFFFFF occurs among the recorded X values. Rounding toward zero versus nearest cannot explain this sign split. A sufficiently wide integer conversion retaining the low dword would permit both rows. The [offline arithmetic](clip_projection.py) derives the rows from the three incident words and checks binary32 representability and low-dword equality. They are predictions for three different vertex iterations. They are **not** three consecutive stack words.

**Existing dump only.** The [image checker](clip_image.py) checks the loader import against the indirect jump at 0059B058 and requires the cell at **005C07E0**. Its on-disk value is not a loaded function address. The [incident reader](../../incident.py) reports the recorded MSVCRT.dll identity from ModuleList even when the cell is absent. If exactly one such module exists and the captured cell points inside it, the reader reports the target RVA and how many of the first 64 bytes are available contiguously. No DLL is opened, no bytes are exported and no additional heap evidence is required. I checked the field order against the installed Ghidra mdmp.Module parser. The local test exercised a missing cell, a target outside the module and a gap inside the prefix.

If covered, the discriminating evidence is the conversion path **through the return of EAX**, including any conditional branch for magnitudes beyond signed range. A wide integer store with its low word returned unchanged supports the numerical possibility. A path that substitutes a signed endpoint or failure value excludes it. An entry jump, isolated opcode, module version or import name alone cannot decide. No loaded implementation or coverage at that address has been verified on the Mac.

## Not verified

No local dump, runtime control word, historical thread identity, matrix translation, face 607 attribution, actual dimensions or vertex data. Other initialization, callbacks or libraries might change precision or rounding. The reported exception floating save area was filled with AA. The [separate extension check](PROJECTION_STACK.md#a-second-check-in-the-exception-context) can test for a flagged second copy. A control word from another thread or later context cannot establish precision during conversion.

## Assumptions

One unchanged emitter per comparison, ordinary 2× getters, finite arithmetic, 24-bit nearest-even x87 operations, the reviewed clamp and wide truncation followed by the low dword store. This constrains the child-scale explanation. A failed check alone cannot establish invalid indices.
