# Clint · check the December 13 shadow crash on EVE

## Verified

**Face 608 was legal. Its number became an address.** At 00528DC2 the upper X clip loads the word beside a point pointer. At 00528DCA it dereferences that word. The [recorded frame](DECEMBER_CAUSE.md) has saved EDI = 00000260 at 001AF794. The independent offset at 001AF840 is 00001C80, or 608 × 12 bytes. There were 628 submitted faces.

**Run locally in PowerShell** from this revision. Both checks are read-only. Keep output private. No launch, capture or upload needed.

```powershell
Set-Location -LiteralPath 'H:\PP-lanes\stability'
python -B incident.py --lab "H:\Primal Prey Recomp\Lab"
python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"
```

Stop on failed checks. Require the December census match before interpreting an empty list. The [frame subset](MODEL_REMAP.md#can-the-selected-groups-coexist-in-one-frame) assumes intact visibility bytes.

## Not verified

**Did one child project all three extreme points into valid slots using stale dimensions?** Confidence is low. Start with the preserved 160164 dump. Addresses and dwords are hex. Counts are decimal.

| Check | Decision |
| --- | --- |
| 001AF7D4 = 005126C9 | A nonzero 001AF7D0 [rules out a polygon overwrite](DECEMBER_CAUSE.md#can-a-polygon-imitate-the-conversion-return). The return could still be stale. |
| Current return and saved position 001AF7D8 = 0 with matching saves, or current return and [growth evidence](CHILD_PROJECTION.md#can-the-root-have-requested-more-than-one-child) such as 001AFBA4 = 0 | Look for `exactly two visits` with no conflict. Zero `Conditional two-visit child candidates` challenges that traversal plus the archive model. |
| 001AF7A4 and 001AF7EC both 3 | Use the reconstructed 607 subset if the reader recovers (26,74), (25,74), (34,75) with X limit above 34. |
| Both zero | With two visits and an ordinary root use [rejected 607](MODEL_REMAP.md#what-if-607-was-rejected-in-x). Use its narrower count only if this draw produced the older polygon and it requires a different scale from 608. |
| Queue extent 001AFB94 and each eligible record's signed Y/X at +228/+22C | Zero fits **and** zero unresolved exclude that scale model. A fit cannot identify the emitter. Ordinary dimensions at production exclude this cause. |

**Only if another dump of this exact exception already exists**, append `--heap "actual-file.dmp"` to the first Python command. The preserved dump lacks these bytes.

1. Require four dwords at 115A134C equal to 0EC59348, 372 decimal, 0EB75020, 628 decimal. Stop on mismatch.
2. Read each signed ID j below. Any outside 0–371 falsifies the all-valid hypothesis. For valid j, compare the pair at 0EC59348 + 8 × j with its stack copy.

| Corner | ID address | Stack | Expected X / Y |
| --- | --- | --- | --- |
| 3 first | 0EB76CA8 | 001AF828 | 80222100 / 4224AB00 |
| 1 | 0EB76CA0 | 001AF818 | 7F9D3600 / 41830A80 |
| 2 | 0EB76CA4 | 001AF820 | 7F36A300 / 4074B700 |

One match excludes purely out-of-array reads. Three distinct matches confirm extreme points in the array. Check timing on mismatch. For verified IDs append `--indices A B C` to the archive command in **1, 2, 3** order using signed decimal values.

## Assumptions

Saves and storage stayed intact. Missing bytes are inconclusive. Confirming the cause also needs the owning child's dimensions at emission and a conversion retaining the low 32 bits on overflow. Later writes remain possible.

**Source proposal only.** Validate all three signed IDs before gathering. Before horizontal clipping, skip and report triangles with every Y below zero or every Y above the verified inclusive limit. Keep equality. The smallest recorded Y is 1,081,390,848. Read Y through the updated point pointer at **both** upper copies. A first-only correction [predicts another read through 608 at 00528DDF](CLIP_REPLAY.md). No patch applied.
