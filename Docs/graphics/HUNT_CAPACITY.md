# Grid capacity across camera changes

## Verified

**At span 22, the setup path requests 559 entries per list. A separate restore path requests 187 for that same span.** The earlier [triangle study](HUNT_FACES.md) compared its proposals with setup capacity. A candidate that fits at setup can exceed the later allocation. No stock game overrun was observed.

### Allocation trace

The [queue storage table](HUNT_SHARED.md#camera-transitions) gives the other allocation sizes for setup, override and restore. The larger override queues still share a 65,536-word index array.

Preferred virtual addresses refer to the private build validated by [hunt_capacity.py](../../staged/graphics/hunt_capacity.py). The script checks the hash, vtable, shifts, scale factors, allocation calls and pointer destinations. The following control flow is a static reading.

- Parser table 005C4AE4 slot +BC resolves to 004FDE20. The call at 00434EF5 follows a comparison against the SHOT label. The supplied help identifies an overhead screenshot operation. Its default span argument at 00434E17 is 200. The slot checks parser state 2. This path is distinct from resizing the display.
- A positive argument can save span +4218, far +4228 and two fog fields in globals 0079244C through 00792458 when the first two saved values are zero. It installs the requested span, sets the height offset and recomputes far. An argument below one takes the restore branch, copying the saved fields back and clearing the saved span, far and height offset. At 004FE3F4 the paths converge on the +6C projection setter. The restore model assumes a previously saved positive span.
- Setup at 004F3530 uses span + 4 before squaring. The two reallocations at 004FDE92 and 004FE104 first divide a positive span by two with truncation and then add four. The three paths multiply the squared value by 3.141592 and 0.26315789803903855, take the ceiling and convert to integer. The ceiling calls are at 004F355F, 004FDF58 and 004FE1CB.
- All three allocate two bytes per entry for each of +47380, +47384 and +47388 and sixteen bytes per entry for each of +4738C and +47390. The override and restore branches release existing storage and write new pointers. Further work arrays use separate sizes. The override branch compares span with 100 and 250 at 004FE223 and 004FE282. The word-list budget alone cannot establish their capacity.
- Counts at +47394, +47398 and +4739C reset at 004F9F5C–004F9F68. At 004FA09E–004FA112, the sample loop appends a word for each newly visited in-bounds cell and conditionally appends the same ID to either or both subsets. No separate capacity check was identified in this append sequence. Any proposed extra cells need their own preflight before changing any list.

### Matched offline comparison

Use the [same synthetic hunt poses](HUNT_FACES.md) with the constructor-derived span 22. Each row has 1,152 views. Union keeps the original order and appends new IDs from the wider sweep. Extended additionally includes all projected columns at unrestricted height. At 4:3 the proposal bypasses extension. Peak columns are independent maxima.

| Target | Original peak | Union peak | Extended peak | Extended views exceeding 187 |
|---|---:|---:|---:|---:|
| 4:3 | 124 | 124 | 124 | 0 |
| 16:10 | 124 | 134 | 145 | 0 |
| 16:9 | 124 | 142 | 151 | 0 |
| 3440×1440 | 124 | 160 | 172 | 0 |
| 32:9 | 124 | 187 | 203 | 258 |

All original and union lists fit 187 in this sample. The 32:9 union reached the exact limit. The 32:9 extended case at grid (40.25, 56.75), yaw 135°, pitch +75° required 124 original, 186 combined and 203 extended entries. The offline guard rejects this entire proposal at 187 and accepts it at 203. It leaves the supplied original sequence unchanged. The check covers both append stages. No truncation, partial list or draw-distance reduction is proposed.

From the graphics lane root, check the gaming lock before each command. The diagnostic uses the Python standard library and private read-only inputs.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_capacity.py $exe $dump
python -B staged/graphics/test_hunt_capacity.py -v
```

## Not verified

No evidence establishes that the screenshot path ran in the incident, that ordinary hunts perform this transition, or that any stock view exceeds capacity. The synthetic poses, angles and appended columns are proposed diagnostics. Actual allocation success, backend limits, ordering requirements and frame costs remain unknown.

## Assumptions

A future opt-in wider route must identify the current allocations and their sizes, discard cached pointers after any transition and check each dependent buffer. If the current route or eligibility is unknown, retain the full original view. Nothing was applied. No rollback is needed.
