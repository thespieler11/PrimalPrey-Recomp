# Mode 2 cell groups

## Verified

The [mode 2 reconstruction](HUNT_CONVERSION.md) now supplies predicted group IDs and follows them through selection, flags and buffer budgets. The input counts below remain useful for checking conversion.

**The first layer takes precedence when two layers resolve to the same group in a cell.** The converted draw lists share a cell marker. A proposed renderer that deduplicates each list independently could submit a shared group twice. The [offline diagnostic](../../staged/graphics/hunt_groups.py) checks selected operands and models this rule with supplied group IDs. It reports counts before grouping for the actual maps.

### Conversion trace

Preferred x86 addresses refer to the private build pinned by the [subset diagnostic](HUNT_SUBSETS.md).

- At 0053872E–00538749 the converter copies each face's layer count and allocates 44 bytes per layer. At 005388C0–005388F4 it copies cell counts and face IDs from map cell offsets +2A and +2C. The call at 00538921 enters 00537390.
- At 005383A4–005383EC each cell receives a first-list count equal to its face count and a second count equal to the sum of layer counts minus the number of faces. All file faces here have at least one layer. At 00538450–005384C8 the first layer of each face supplies one intermediate ID. Later layers go to a separate list. The intermediate ID comes from layer +28. It is not the texture index.
- At 005384F2–0053853D the first list maps each ID through a 56-byte record at +8. Negative results are skipped. Otherwise the code compares the cell index with a marker at +18 of a 28-byte group record. If different, it stores the cell index and emits the group. A marker initialization to −1 appears at 00537E10.
- At 005385AF–00538602 the later list uses the same group records and cell index. The cell index advances at 0053866B–00538678, after both lists. The model retains first occurrence within each pass and resets eligibility for each cell. It refuses unknown mappings. A negative resolved ID and a missing mapping have different meanings.
- The output record is 32 bytes. Count/pointer pairs +00/+04 and +08/+0C hold the intermediate lists. Pairs +10/+14 and +18/+1C hold filtered groups. See 0053859C, 00538666 and the copies at 005396AC–0053983D. The parser copies these into its own 64-byte cells. The last two pairs become +30/+34 and +38/+3C used by 004FAF00.

### Counts from the private files

These count one occurrence per cell reference. A face shared across multiple cells contributes to each cell. No group ID or submitted draw count is inferred.

| Map | First-layer references | Later references | Peak first in a cell | Peak later in a cell | Peak combined |
|---|---:|---:|---:|---:|---:|
| Each hunt | 94,337 | 139,264 | 62 | 111 | 151 |
| Gallery | 17,670 | 0 | 108 | 0 | 108 |

For the [synthetic poses](HUNT_FACES.md), each aspect covers 1,152 cases. This comparison uses the [setup budget](HUNT_CAPACITY.md) and includes all projected columns for the wider views. It keeps the 4:3 selection unchanged. Each column is a separate maximum. The final column compares the proposed selection to its own matched original view.

| Target | First peak | Later peak | Combined peak | Largest increase over matched original |
|---|---:|---:|---:|---:|
| 4:3 | 4,261 | 6,816 | 10,709 | 0 |
| 16:9 | 5,159 | 7,952 | 12,626 | 2,185 |
| 3440×1440 | 5,790 | 9,025 | 13,996 | 4,204 |
| 32:9 | 6,442 | 10,216 | 16,404 | 7,157 |

The total bounds the number of references available to the per-cell filter under the modeled mapping. It does not predict frame time, vertex count or memory use. The 32:9 experiment includes cases already rejected under the smaller restore allocation.

### Reproduction

Check the gaming lock before running each command from the lane root. These tools use the Python standard library and read the pinned local files without exporting game assets.

```powershell
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_groups.py $exe $dump
python -B staged/graphics/test_hunt_groups.py -v
```

## Not verified

Runtime group contents, active camera, object membership and final draw order remain unverified. Synthetic tests establish the filter behavior for supplied IDs only. No visual improvement or regression is claimed.

## Assumptions

Maintain stable first-layer ordering and share the conversion marker between passes only within each cell. Validate live group membership and shared queue loads before a wider route advances. Keep the original view if any required state is unknown. No install or rollback is required.
