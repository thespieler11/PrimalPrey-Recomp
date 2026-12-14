# Overlapping shadow receivers

## Verified

**Separate fresh builds from cache hits before comparing shadow coverage.** The [offline diagnostic](../../staged/graphics/hunt_receivers.py) found no direct clear of the mode 2 marker set inside the shadow scan. Carrying markers between fresh builds can change the second selection even if the first volume rejected the shared triangle. This warrants an observation in a future approved trial. Leave the original renderer and staged profiles intact.

### Reset ordering

Preferred x86 addresses refer to the pinned image in the [graphics handoff](../../AGENT_COMMS/lanes/graphics-engine.md). Setup at 004F3BDC calls 004EAEF0 for a bulk reset. The helper at 004EAE60 sets a byte at +47230, appends the ID at +47238 and increments +4723C on the first visit. It returns one for an already marked ID. The selective clear at 004EAEB0 walks those IDs and resets +4723C.

| Parser slot | Entry | Mark call | Clear call | Local order |
|---|---|---|---|---|
| +190 | 004E2EA0 | 004E3BD1 | 004E3B75 | Before mark |
| +194 | 004E4880 | 004E51D8 | 004E5182 | Before mark |
| +1BC | 004EACD0 | — | 004EAD1A | Conditional on +10 and +47268 both equal to two |
| +1C0 | 004EEAC0 | 004F07E7 | 004F0B1D | After mark, after 004F0B16 clears the other set |
| +264 | 00511A80 | 00511FE2 | 00512159 | After mark, **other set only** via 004EAC50 at +471FC |

The audit removes each clear from the local control-flow graph. For +190 and +194 the mark then becomes unreachable from entry. For +1C0 and +264 normal return becomes unreachable from the mark. The +264 cleanup targets different storage. The audit checks direct calls in that routine and treats callees as returning normally. It cannot exclude indirect effects.

At 0050ABA3 the descriptor loop calls +25C, which can reach +264 at 0051316E. The loop continues at 0050AC11. In contrast, the calls to +1BC and +1C0 at 0050B501 and 0050B525 are in 0050B1A0, called at 0050A34B after the shadow pass and queue consumers. The conditional branch at 0050B4FB can skip +1BC and still reach +1C0. Neither site establishes a per-descriptor reset.

### Replaying neighboring builds

The pinned incident dump contains zero at the plane bypass byte 00792464 and zero at cell padding 00792468. These are snapshot values. The model uses six inward-facing planes around the central half of a cell in X and Z, spanning the full map height. The cell covers the test volume without padding. Each ordered pair starts empty and uses two adjacent cells sharing an edge. Both orders are tested.

The replay walks inclusive cell bounds with X outside and Z inside. It retains first-layer references with flag bit zero set, marks each once, then rejects a triangle when all three corners are strictly negative against any one plane. The threshold is zero at 005C0BF8. Contact survives. The optional bypass ignores rejection. The 483-triangle append limit leaves subsequent visits marked. No single-cell probe reached that limit.

For each cell, an independent coordinate-range check matched the ordered plane selection. For each pair, replaying with the first build's markers matched removing those IDs from the second fresh selection in order. The last three columns count pairs and can overlap.

| Map | Ordered pairs | Second selection changed | Includes a face rejected by first | Nonempty second became empty |
|---|---:|---:|---:|---:|
| cretaceous13.zon | 16,128 | 13,586 | 11,151 | 175 |
| cretaceous24.zon | 16,128 | 13,586 | 11,151 | 175 |
| trophy_gallery.ZON | 3,968 | 2,711 | 994 | 574 |

A reproducible hunt example uses row-major cells 1695 → 1631. With fresh markers the second build accepts 18 faces. With carried markers it accepts nine. Of the nine skipped faces, eight failed the first volume's plane test. Gallery cells 628 → 627 go from 17 to two, including 12 previously rejected faces. These are geometry probes only. They do not measure missing pixels or the frequency of this situation during play.

### Cache eligibility

At 004DC3F8–004DC404 setup copies input +70/+74 to +4284/+4288. The producer at 00502DD2–00502E35 checks parser +10 equal to two, the matching flag for source +5A equal to one or zero respectively, source +0C bit 0x20 clear and space below 80 descriptors. It writes the source kind to descriptor +10. The cache path separately handles kind two. This producer only demonstrates zero and one.

For an existing nonnegative owner slot, 0050A6CB calls the timeGetTime import. The code subtracts descriptor +90 and compares the signed 32-bit result. The pinned dump gives these thresholds.

| Descriptor kind | Address | Last retained elapsed tick | First expired tick |
|---|---|---:|---:|
| 0 | 00792460 | 0 | 1 |
| Nonzero | 005FCE50 | 100 | 101 |

Retention sets slot state one at 0050A749. Expiration calls +270 and clears the owner and descriptor references at 0050A729–0050A72E. A linked descriptor may instead receive −2 at 0050AA31–0050AA3C. Only −1 passes the new-slot test at 0050AACA. Slot and working texture availability still matter. A new stamp is stored at 0050ABB3 after +25C returns. Even a call to +25C can skip the receiver scan at 00512E66 or 00513048.

### Reproduction

Run the prescribed graphics gaming check before each Python command. Stop on GAMING. The audit reuses the existing [Capstone dependency and license](HUNT_PLACEMENTS.md). No new downloads or assets.

```powershell
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
python -B staged/graphics/hunt_receivers.py $exe --dump $dump
python -B staged/graphics/test_hunt_receivers.py
```

## Not verified

Live marker lifetime, descriptor order, type-to-actor mapping, actual shadow volumes, cache hit rates and visual impact remain open. No game run, capture, patch, profile change or deployment. Nothing to apply or roll back.

## Assumptions

The [first-layer mapping](HUNT_GROUPS.md) lets one file face ordinal stand for each first-layer ID. Positions use native map units. Finite plane arithmetic uses Python floating point. The marker scenarios deliberately bracket two policies for consecutive fresh scans. The incident controls describe one instant. Do not apply the pair counts to cached emission or reduce the [shadow budget](HUNT_SHADOWS.md) based on them.

For a future approved observation, compare +4723C at entry and exit of consecutive +264 calls on the same parser, together with descriptor kind, age, cache decision, +214, slot +30 and any intervening clears. If fresh scans and cached emission cannot be separated, preserve the reference view. Never clear the shared array speculatively. It also serves the other three scans.
