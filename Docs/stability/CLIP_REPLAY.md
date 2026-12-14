# Triangle 608 · Mac arithmetic review

## Verified

These results use the numbers in [triage](../../TRIAGE.md), [the producer trace](VERTEX_PRODUCER.md) and the layout in [incident.py](../../incident.py). They can be checked without Windows, the EXE or Lab. From the worktree root run

```sh
~/.local/re-venv/bin/python -B Docs/stability/clip_replay.py
~/.local/re-venv/bin/python -B -m unittest discover -s Docs/stability -p 'test_clip*.py' -v
```

### Two different places to add four

Using the documented ESP of `001AF754`, two sets of five saved words, two return addresses and two argument pairs put the fill frame base at `001AF7FC`. The second edge's endpoint slots are at `001AF78C` and `001AF790`. Let `s` be the latter. After lower clipping, the notes give `*s = 00792D68`. All additions here are in bytes.

| Expression | Address used | Value from the notes or replay |
| --- | --- | --- |
| Read at `*s` | `00792D68` | First component, zero |
| Read at `(*s) + 4` | `00792D6C` | Second component, `C1A00E99` |
| Read at `s + 4` | `001AF794` | Saved EDI, `00000260` |
| Use that saved word as an address | `00000260` | Reported read fault at `00528DCA` |

The frame independently puts saved EDI at `001AF7FC − 68 = 001AF794` (hex). The loop offset gives `0x1C80 / 12 = 608` exactly. This is the zero-based triangle ordinal, inside the 628 submitted records. Its address in the candidate allocation is `0EB76CA0`. It tells us none of the three vertex indices.

### Arithmetic control

The first Y sum is 2,191,090,176 (`82996200` in hex). This is the **only** signed overflow in the 32-step lower replay. The first X sum is −10,959,872. As long as the endpoints straddle zero their X sum cannot overflow a signed word. Every midpoint X and every bound choice agrees between the two calculations below.

| Midpoint rule | First midpoint | Final midpoint | Final Y bits |
| --- | --- | --- | --- |
| Wrap the sum to 32 bits before arithmetic shift | (−5,479,936, −1,051,938,560) | (0, −1,046,475,111) | `C1A00E99` |
| Keep the full sum before arithmetic shift | (−5,479,936, 1,095,545,088) | (0, 1,095,508,836) | `414C2364` |

The image starts with low, high and destination at `00792DA0`, `00792D68` and `00792D58`. At each nonzero midpoint the previous low or high becomes the next destination. Replaying these swaps leaves `00792DA0` at (−1, −1046475112), `00792D58` at (1, −1046475110) and `00792D68` at (0, −1046475111). This matches the three addresses used by [incident.py](../../incident.py) and the published EDI.

Only the first rule reproduces the published scratch result. Changing the midpoint width alone leaves the upper X decision and adjacent stack address unchanged in this model.

For each candidate limit (127, 63, 31), both first-edge X values exceed the limit. The second edge spans both boundaries. The original closing pair also spans both boundaries when evaluated in isolation. The fault interrupted edge two. None of the 20,806 ordered pairs within the conservative projected intervals reaches the upper branch under the published predicate.

### What the missing limit can change

Write U for a nonnegative signed upper limit. The original X coordinates satisfy X₃ < 0 < X₂ < X₁. Applying the documented comparisons to the first two original pairs gives the following complete partition. The table predicts geometric tests only, without inferring the orientation of a later pointer read.

| U, inclusive | Edge 1 (X₁, X₂) | Edge 2 (X₂, X₃) |
| --- | --- | --- |
| 0 to 2,134,287,103 | Reject | Lower and upper |
| 2,134,287,104 = X₂ | Upper | Lower and upper |
| 2,134,287,105 to 2,141,009,408 = X₁ | Upper | Lower only |
| 2,141,009,409 to 2,147,483,647 | Inside | Lower only |

Edge two spans zero, so it passes the outside checks for every U in the table. Its high endpoint is unchanged after the lower clip. The upper comparison therefore reduces to U ≤ X₂. If the setter produced `2 × dimension − 1`, U must be odd. **Equality is then impossible because X₂ is even.** For any such nonnegative U consistent with reaching the upper branch on edge two, edge one would be rejected. This conclusion does not depend on choosing 64, 32 or 16.

The [reported EFLAGS](../../TRIAGE.md) are `00210246`, with bit 6 (ZF) set. This alone cannot establish equality at the upper comparison. If a direct integer comparison of X₂ and an odd U supplied ZF, it would clear ZF. The [image review](CLIP_IMAGE.md) now confirms that a later self-XOR sets ZF unconditionally. The same review corrects the lower test to include X = 0.

### Edge order rules out equality without relying on the setter

The helper receives the same two slot addresses at `00528E9C`, `00528F08` and `00528F6E`. The caller resets their contents for pairs (1,2), (2,3), (3,1). At the first two calls X decreases, so the low slot is on the right. When an upper copy occurs, the right slot plus four selects the saved ordinal at `00528DCA`. For increasing X the low slot is on the left. In that case the first adjacent read gets the right point's X and the later read at `00528DDF` would use the saved ordinal. Tied X takes the first ordering.

At U = X₂, **edge one would already read through 608 at the same instruction**. Its low X equals U, so the strict greater-than rejection fails. Its high X exceeds U. No lower clip changes this pair. With unchanged slot layout, ordinal, limit and read accessibility, that is inconsistent with the reported second-edge return PC. For nonnegative limits the first failure on edge two therefore requires **0 ≤ U ≤ 2,134,287,103**. The earlier inclusive upper threshold still describes edge two considered alone.

For any three X values with nonnegative U, an edge reaches upper exactly when its closed X interval contains U. The union of the first two intervals contains the entire triangle X range because both include X₂. The closing edge cannot be the first such edge. The tests compare this condition with the ordered model on 2,058 boundary cases including ties and signed extremes. This is a local diagnostic for interpreting a matching frame. It assumes valid input point reads and stable state between edges.

### A necessary test for earlier submitted faces

**In a stable submission the third address of face 608 must be disconnected from both of its other addresses in faces 0–607.** This is stronger than checking whether an earlier triangle shares one of the two crossing edges.

The gather loop at `00529A00–77` starts at ordinal zero. Each pass calls 00529457 unconditionally before incrementing. That function calls 00528E70 before testing the output count. The first two edge calls occur even if the first edge is rejected. Assume that earlier reads through ordinals 0–607 would have failed too, and that the limit, point addresses and X values stayed fixed. The fault at 608 alone does not prove these assumptions.

1. Each earlier face that returned must have had all three X values strictly below U or all strictly above U. Even one equal to U would invoke the upper copy.
2. Treat each gathered address as a vertex. Join vertices used together in any **earlier** face. Sharing one vertex forces the same strict side throughout a connected component. No coordinates for the other vertices are needed.
3. At 608 the first two X values are above U and the third is below. Any earlier chain from vertex 3 to vertex 1 or 2 contradicts the assumptions. A chain linking only 1 and 2 is fine. The final face itself must be excluded from the graph.

[The prefix checker](clip_prefix.py) takes exactly 7,308 bytes of proposed submitted records 0 through 608 in order, three little-endian signed dwords per face. Run `python -B Docs/stability/clip_prefix.py /path/to/private-prefix` only where such data already exists. It reports a shortest chain and treats indices differing by multiples of 2²⁹ as aliases because the gather scales by eight in a 32-bit address. Source-model order, group filtering and local 16-bit indices are not interchangeable with submitted faces.

I tested both outcomes on synthetic 609-record inputs. For all 1,225 ordered choices of two earlier unordered triangles on five vertex IDs (including repeats), the connectivity result agreed with assigning the two free vertices to the two sides of U = 127 and testing the actual edge predicates. A chain would require reviewing ordering, indexing, changing data or read accessibility. No chain means only that the earlier connectivity permits the recorded split. **The original dump lacks these faces.**

### Where would the triangle go with both lookups corrected?

This is an offline arithmetic comparison using the six published words. It assumes the [proposed point-level Y reads](DECEMBER_CAUSE.md#mitigation-proposal-only) and the reviewed square setters. The fault interrupted edge two before any upper bisection. No executable was modified.

1. Edge one emits nothing. At 00528D95–98 the lower clip stores the inverse ordering bit at +402C. The upper path ORs in the ordering bit at 00528E41–46. Both crossing edges therefore set +402C regardless of direction. The builder adds two points at each of 00528F25 and 00528F8B. It copies them in input order, then repeats the first point for closure at 00528FBD–CA.
2. For U = V = 127, the arithmetic gives the following four points before closure. Wrapped means the original 32-bit ADD then SAR for both axes. Wide means a full signed sum then floor division by two at every midpoint.

| Edge | X | Y wrapped | Y wide |
| --- | ---: | ---: | ---: |
| 2 | 127 | −1,046,474,985 | 1,095,508,835 |
| 2 | 0 | −1,046,475,111 | 1,095,508,836 |
| 3 | 0 | −1,040,962,658 | 1,104,397,898 |
| 3 | 127 | −1,040,962,531 | 1,104,397,897 |

3. Every wrapped Y is negative. At 00529034–37 the vertical helper rejects when the higher Y is negative. Every wide Y exceeds V. At 0052902A–2C it rejects when the lower Y exceeds V. Either path returns zero. At 005291CD–CF the scan jumps directly to its epilogue before updating row bounds at 00529201 onward. This includes the edge back to the first point.
4. At gather entry 00529949/55 set the row minimum above the maximum. The fill loop increments the minimum through the maximum at 00529563–87, exiting when minimum exceeds maximum. Assuming ordinary completed preceding fills, without a new row update the comparison at 005294B0–B6 skips the byte spans. Thus neither arithmetic model predicts a pixel contribution from this submitted triangle. This says nothing about the intended source triangle or the remaining 19 submissions.

Run [the replay](clip_replay.py) for limits 31, 63 and 127. A separate three-slot rotation with ctypes signed arithmetic agreed on all four pairs for both widths for each X limit 1 through 127. The wrapped maximum Y was −1,040,962,531 and the wide minimum was 1,095,508,835. Ghidra and Capstone agreed on all 119 instructions from 005291A0 through 00529308, including the early return.

### Constraints on the upstream explanation

- The three gathered pairs are distinct. If all came from one unchanged array with a single base and stride, they require three distinct source addresses. A single repeated bad index cannot explain all three pairs under those conditions.
- All six signed integers have a common divisor of 128 and convert exactly **numerically** to binary32. This differs from treating their bits as floats. Neither check establishes a float source. The third X is negative, so even a larger positive scale applied to nonnegative normalized values cannot explain the triplet with ordinary in-range signed conversion.
- With a finite component in [0, 1], a 2× scale and a positive dimension no larger than 1152, the largest output before conversion is 2,302. Substituting the documented hunt rectangle for the 64×64 texture dimensions alone cannot account for any of the six components.

## Not verified

No original bytes or runtime data were read for this review. The upper limit, live indices, source allocation, actual dispatch and origin of the extreme coordinates remain unknown. Neither the next upper read nor the closing edge is an observed execution. The wide-sum calculation is a control only. No game behavior or fix was tested.

## Assumptions

The replay uses the published frame sizes and the signed X tests checked in the [image review](CLIP_IMAGE.md). The later load through the left slot plus four is present in the image. Its predicted value depends on retaining the same state past the recorded fault.
