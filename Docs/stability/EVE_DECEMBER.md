# Clint · check the December 13 shadow crash on EVE

## Verified

**Face 608 was legal. Its number became an address.** The [image and recorded frame](DECEMBER_CAUSE.md) explain the read at 00528DCA. The upper X clip follows the word beside a point pointer. At 001AF794 that word is saved EDI = 00000260. The independent offset at 001AF840 is 00001C80, or 608 × 12 bytes. There were 628 submitted faces. Addresses and dwords below are hex. Counts are decimal.

**Run locally in PowerShell** with this revision in the stability checkout. Both commands read existing files only. Keep the output private. No launch, new capture or upload is needed.

```powershell
Set-Location -LiteralPath 'H:\PP-lanes\stability'
python -B incident.py --lab "H:\Primal Prey Recomp\Lab"
python -B Docs/stability/model_counts.py "H:\Primal Prey Recomp\Lab"
```

Stop interpreting a failed check. The first command requires the preserved 160164 dump, incident settings, manifest and original ZIP. The second audits the archived models. Require **zero incomplete predictions** before using an empty candidate list.

## Not verified

**Did one child project all three extreme points into valid slots using stale dimensions?** Confidence is low. The preserved dump lacks the face, point and renderer binding bytes. Start with the stack.

| Evidence | Decision |
| --- | --- |
| 001AF7D4 = 005126C9, 001AF7D8 = 0, then 001AF7DC/E0/E4 = 001AF860 / 001AF870 / 0EB75020 | If current, expect `exactly two visits`. Check `Conditional two-visit child candidates`. Zero challenges this traversal plus the [archive model](MODEL_REMAP.md). A positive position or missing saves leave the wider search open. |
| 001AF7A4 and 001AF7EC both 3 | Only if the reader also recovers face 607 as (26,74), (25,74), (34,75) with X limit above 34, compare the separate 607 subset. |
| Queue extent at 001AFB94 and each eligible record's signed Y/X at +228/+22C | Read the two `scale test` summaries. Zero fits **and** zero unresolved exclude that arithmetic model. A fit allows the scale. It cannot identify the emitter. Ordinary dimensions at production exclude this cause. |
| Only in an existing second dump of **this same exception**, append `--heap "actual-file.dmp"` to the first Python command | Require 115A134C through 115A135B = 0EC59348, 372 decimal, 0EB75020, 628 decimal. Stop on mismatch. Check signed IDs at 0EB76CA0/A4/A8. Any ID outside 0–371 falsifies the all-valid hypothesis. |
| For valid ID j, compare the pair at 0EC59348 + 8 × j with its copy at 001AF818/20/28 | Third corner first, expect 80222100 / 4224AB00. One match excludes purely out-of-array reads. Three distinct matches confirm the extremes were in the array. A mismatch challenges storage or timing. Later writes remain possible. |

## Assumptions

These tests assume intact saves and unchanged storage. Confirming the cause also needs the owning child, compatible dimensions **when emitted** and a conversion retaining the low 32 bits on overflow. Missing bytes are inconclusive. Keep only the counts, match outcomes and unresolved checks for the local handoff.

**Source proposal only.** Validate all three signed IDs before gathering. Before horizontal clipping, for a verified inclusive Y range [0,V], skip and report a triangle if every Y is below zero or every Y exceeds V. Preserve equality. The smallest recorded Y is 1,081,390,848. For crossing triangles, read Y through the updated point pointer at **both** upper copies. A first-only correction [predicts another read through 608 at 00528DDF](CLIP_REPLAY.md). No patch applied.
