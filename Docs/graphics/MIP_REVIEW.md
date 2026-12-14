# Wall and mud texture review across distance

## Verified

**Keep the authored mip chain and leave both 2× pilots off.** The offline sampler preserves all seven levels for each test texture. At full magnification the pilots respond more strongly to small UV shifts. The available numbers do not establish whether that looks sharper or shimmers in motion.

### Scope and identity

The [CPU sampler](../../Tools/stx/mip_review.py) recognizes two exact STX and PNG hash pairs from the existing [private waifu2x pilot](samples/README.md). Sources are local game files and existing outputs in `Tools/stx/out/pilot01/after`. No downloads or new model runs were needed. The tool uses the local [STX dependencies](../../Tools/stx/requirements.txt). It creates no asset files.

- Both inputs have embedded 888 color, no alpha plane and one four-point region. Interpreted as little-endian float pairs, the region runs (1,0), (0,0), (0,1), (1,1). Region semantics remain open. This experiment leaves the descriptor and regions untouched.
- An unrecognized STX returns no override. A missing or mismatched pilot for a recognized source leaves the original chain active. The command reports an unavailable comparison if either pilot is missing. The sampler has no installation route.
- Each chain contains 262,128 RGB bytes over 256² through 4². The extra 512² level adds 786,432 RGB bytes per texture. These are payload sizes before device formats or alignment.
- Re-encoding decoded RGB to BGR matched every source mip payload. After exposing region points, the [converter](../../Tools/stx/README.md) still passed all 307 byte-exact round trips through 765 PNG levels, including 72 files with regions.

### Transition and movement

Use LOD relative to the original dimensions, wrapped bilinear samples at texel centers and trilinear interpolation in RGB code values. Below LOD 0 the extra level's weight is min(1, −LOD). From LOD 0 onward use only the original levels, clamping to the last available level. If a future renderer computes LOD from the new 512² dimensions, account for the one-level offset exactly once. Keep normalized UVs and the original mip order.

For each texture the sampler matched the original at 29 LODs from 0 through 7 on a 259×259 UV grid. A separate scalar reader checked five positions per LOD directly against BGR bytes. The following are mean absolute channel differences versus the magnified original at all 512² pilot texel centers, in levels out of 255.

| Surface | LOD −1 | −0.75 | −0.5 | −0.25 | 0 |
|---|---:|---:|---:|---:|---:|
| Wall panels | 1.8379 | 1.3784 | 0.9189 | 0.4595 | 0 |
| Cracked mud 2 | 2.4845 | 1.8634 | 1.2422 | 0.6211 | 0 |

At LOD −1, shift by one quarter of an original texel with wrapping. Sample four phases per axis per texel, including tile boundaries. Values compare successive samples of the **same** image.

| Surface | Axis | Original mean | Pilot mean | Original peak | Pilot peak |
|---|---|---:|---:|---:|---:|
| Wall panels | X | 1.2881 | 1.6362 | 13.75 | 25 |
| Wall panels | Y | 1.2838 | 1.6223 | 21.25 | 35 |
| Cracked mud 2 | X | 1.7478 | 2.2047 | 20.75 | 36 |
| Cracked mud 2 | Y | 1.6758 | 2.1070 | 18.75 | 35 |

### File-layer coordinates

The [map probe](../../staged/graphics/mapped_mips.py) shares the validated type 23 [layer walk](../../staged/graphics/hunt_conversion.py). It matches full texture keys and samples each triangle's vertices, edge midpoints and centroid. Interpolate the UVs before wrapping to preserve negative values and tile crossings. Each file triangle gets equal weight, regardless of visibility and projected area.

| File and exact texture stem | Matching triangles | Linked to cells | Zero-based layers | UV probes | Mean absolute change at LOD −1 | Estimated change after layer weights |
|---|---:|---:|---|---:|---:|---:|
| Gallery, wall_sides | 1,463 | 1,463 | 0 | 10,241 | 1.9263 | 1.9263 |
| Cretaceous 24, cracked_mud2 | 11,230 | 11,135 | 2–6 | 78,610 | 1.7655 | 0.4893 |

All 88,851 probes matched the original at each of seven sampled LODs from 0 through 7. Gallery wall corner alpha is 255. Mean interpolated mud alpha is 71.61. The estimate multiplies each change by its interpolated alpha fraction and the remaining transmission of later layers under a straight source-over hypothesis. Cretaceous 13 refers to **cracked_mud**, so it received neither pilot. Do not apply a substring match across hunts.

The largest estimated per-face mean changes in this sample occurred on gallery face 3152 and Cretaceous 24 face 27174. These are candidates for a matched material comparison. A large difference alone says nothing about quality.

### Detail texture dependency

Both STX headers name `GroundTexture-Dt_ground--24-0` via `TXT-DetailID`. The local detail STX has five 888 levels from 64² to 4². In the pinned image, 004F1706 references the tag. Parser +10 equal to 2 gates the lookup through +4270, while 1 uses +42E4. The success path at 004F175F–004F1778 calls +CC and stores a reference at texture +524. The alternative paths clear that field. Trace the consuming pass and detail UV scale before treating either pilot as a complete material.

### Reproduction

From the graphics lane root with the existing private pilot and local dependencies, run the checks below. No apply or rollback step is needed.

~~~powershell
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$homeDir = 'H:\Primal Prey Recomp\Primal Prey\Home'
foreach ($tool in 'Tools/stx/mip_review.py', 'staged/graphics/mapped_mips.py') {
    $gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
    if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { break }
    python -B $tool $homeDir
    if ($LASTEXITCODE -ne 0) { break }
}
~~~

The [ground detail follow-up](GROUND_DETAIL.md) repeats the comparison with the original second stage and measures sensitivity to vertex shading. Both candidates remain held.

## Not verified

Runtime texture routing, blend state, detail pass, gamma, animated stability, region interpretation, memory overhead and image quality remain unverified. No game launch, GPU inference, capture, repack or deployment occurred in this comparison.

## Assumptions

The review uses fixed idealized LODs, repeated normalized coordinates and the existing private candidate pair. It excludes material lighting, fog, anisotropy, detail modulation, visibility and perspective. Keep original sampling for all assets until a matched, approved review supports a change.
