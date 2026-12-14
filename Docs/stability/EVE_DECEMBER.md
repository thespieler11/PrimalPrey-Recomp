# Clint · December 13 shadow crash on EVE

## Verified

**Face 608 was legal. Its number became an address.** At 00528DC2 the clip reads the word beside a pointer slot. At 00528DCA it follows that word. [Saved EDI](DECEMBER_CAUSE.md) at 001AF794 equals 00000260. Offset 00001C80 at 001AF840 independently gives 608 × 12 bytes among 628 faces.

**PowerShell on EVE**, using this revision. Read-only. Keep results private.

```powershell
Set-Location -LiteralPath 'H:\PP-lanes\stability' -ErrorAction Stop
python -B incident.py --lab "H:\Primal Prey Recomp\Lab"
python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"
```

Stop on errors. Require a December census match before interpreting empty lists.

## Not verified

**Did stale child dimensions produce extreme points in valid slots?** Low confidence. Use dump 160164. Addresses and dwords are hex, counts decimal.

| Check | Decision |
| --- | --- |
| Origin 001AF9B0, extrema 001AF9A0 and 001AF988, reciprocal 001AF9C8 | `No common X dimension` excludes the [24-bit model](PROJECTION_STACK.md#recover-x-without-the-view-matrix) under the printed assumptions. Check the extra origin assumption for the active-box fallback. |
| Queue extent 001AFB94 and each eligible child's signed Y/X at +228/+22C | Zero fits **and** zero unresolved exclude that scale model. Ordinary dimensions at emission defeat this cause. |
| 001AF7D4 = 005126C9 | Nonzero 001AF7D0 [rules out polygon overwrite](DECEMBER_CAUSE.md#can-a-polygon-imitate-the-conversion-return). The return could still be stale. |
| Current return plus either 001AF7D8 = 0 with matching saves or [growth evidence](CHILD_PROJECTION.md#can-the-root-have-requested-more-than-one-child) such as 001AFBA4 = 0 | Look for `exactly two visits` without conflict. An empty two-visit list challenges the traversal or archive assumptions. |
| 001AF7A4 and 001AF7EC both 3 | Use reconstructed 607 if the reader recovers (26,74), (25,74), (34,75) with X limit above 34. Different scales with two visits require the child to start at 608. |
| Both zero | With two visits and an ordinary root use [rejected 607](MODEL_REMAP.md#what-if-607-was-rejected-in-x). Use the narrower count only if this draw produced the older polygon and it needs a different scale. |

**Only for an existing second dump of this exact exception**, append `--heap "actual-file.dmp"` to the incident command. The original lacks these bytes.

1. Require four dwords at 115A134C equal to 0EC59348, 372 decimal, 0EB75020, 628 decimal. Stop on mismatch.
2. Any signed ID j outside 0–371 falsifies the all-valid hypothesis. For valid j compare 0EC59348 + 8 × j with the stack pair.

| Corner | ID address | Stack | Expected X / Y |
| --- | --- | --- | --- |
| 3 first | 0EB76CA8 | 001AF828 | 80222100 / 4224AB00 |
| 1 | 0EB76CA0 | 001AF818 | 7F9D3600 / 41830A80 |
| 2 | 0EB76CA4 | 001AF820 | 7F36A300 / 4074B700 |

One match excludes purely out-of-array reads. Three distinct matches confirm extreme points in the array. Pass verified decimal IDs to the archive command as `--indices A B C` in **1, 2, 3** order.

## Assumptions

Assume intact saves and stable storage. Confirmation needs the emitting child's dimensions and a conversion retaining the low 32 bits on overflow. Missing bytes are inconclusive.

**Source proposal only.** Validate all three signed IDs before gathering. Before horizontal clipping, report and skip triangles with every Y below zero or every Y above the verified inclusive limit. Keep equality. The smallest recorded Y is 1,081,390,848. Read Y through the updated point pointer at **both** upper copies. A first-only correction [predicts another read through 608 at 00528DDF](CLIP_REPLAY.md). No patch applied.
