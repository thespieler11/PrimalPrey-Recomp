# Ground detail and texture comparisons

**Hold both texture pilots.** Compare G0 and G1 with matched terrain settings. At the closest modeled distance, enabling the original detail layer had over three times the effect of swapping the base image in either sample. These measurements cannot establish preference or sharpness.

## Verified

### Two independent gates

[ground_detail.py](../../staged/graphics/ground_detail.py) reads the pinned private image as data and checks instruction operands. It compares the installed config with the incident inputs and profile outputs generated in memory.

| Source | gfx_texdetail | gfx_terrainblending | gfx_landmipmapped |
|---|---:|---:|---:|
| Installed config at review | 0 | 0 | 1 |
| Incident 20261213-161014, G0 through G5, held Q2 | 1 | 1 | 1 |

An installed-versus-trial comparison would change two controls. The first requests a second texture stage. The second controls whether later terrain layers reach the mode 2 group walk. A missing mud layer can invalidate a texture comparison before filtering enters the picture.

- 00524727, 00525054 and 00525A85 associate gfx_texdetail with +44. 00525FDB and 004DC3E6 pass it through setup +5C to parser +4270. At 004F3F1E–54 the code clears it if +4558 lacks bit 0x10 or either unsigned word at +455C and +455E is below two.
- At 004F1706 the TXT-DetailID path for parser mode 2 tests +4270. Mode 1 checks +42E4 separately. A successful lookup through slot +CC can populate texture +524 at 004F1778.
- 005252E0, 0052601B and 004DC44E take gfx_terrainblending through +B4 and +8C to parser +42A0. The zero branch at 004FB767 skips the later cell list (+38/+3C). The primary list uses +30/+34.

### Texture evidence

Both original 256² RGB bases specify GroundTexture-Dt_ground--24-0 and wrapped coordinates. Stage zero multiplies texture and diffuse. Mud also requests source alpha and inverse source alpha. The embedded detail file at `Home/2d art/detail textures/Dt_ground.stx` has SHA-256 `6314bec577118be1b4ce041b2de021217524d116de70607fd3598307566b73d1`. Its RGB channels are equal at all five levels. The STX reader keeps leading material tags separate from descriptor tags. All 307 files still round-trip byte for byte through 765 PNG levels.

| Detail side | 64 | 32 | 16 | 8 | 4 |
|---|---:|---:|---:|---:|---:|
| Mean channel value | 132.894 | 128.430 | 125.930 | 133.875 | 132.250 |
| Standard deviation | 14.767 | 9.091 | 4.852 | 1.179 | 0.433 |

1. TXT-TSIndex resolves to texture +4D0 at 0052C79C. The detail file requests stage 1. Its Modulate2x, Texture, Current, SelectArg1 and Diffuse settings correspond to +4D4 through +4E4. The [legacy Direct3D definitions](https://raw.githubusercontent.com/wine-mirror/wine/master/include/d3dtypes.h) provide the numeric mapping. Microsoft's [operation](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dtextureop) and [argument](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dta) pages cross-check the fixed-function names only.
2. TXT-RepeatU and TXT-RepeatV feed +504/+508 at 00530254 and 00530277. Both are 36. The binding loop checks successive indices via +524 at 004FADB8–DF. It selects a coordinate set by stage, copies the repeat factors into +4980/+4990 indexed by stage and binds through device slot +8C.
3. Both group walks can queue type 0x37 at 004FB05E and 004FB840. The draw path calls the binder at 004FEDE5. With bit 0x40 clear, 004FEF47–DA copies nine words of 32 bits each. It writes a color at +18, then multiplies +1C/+20 by +4984/+4994 into +24/+28 in a 44-byte vertex. The second coordinates therefore use scaled, unwrapped float32 corners. The other branch has offsets.
4. 00530135–0053020C defaults TXT-TSMIPFilt to Linear and caps +4F8 against a limit at +64. 004FACC6–DC sends that field to state 18 through device slot +94. This leaves the effective filter and uploaded levels open.

### Paired offline measurements

[detail_samples.py](../../staged/graphics/detail_samples.py) uses the [held near-level pilots](MIP_REVIEW.md) and checks all three pinned maps. Exact texture keys select 1,463 primary gallery wall triangles and 11,230 later cracked_mud2 triangles in Cretaceous24. Both are last layers on code-7 faces. Cretaceous13 uses a different mud key. Each face contributes its three corners, three edge midpoints and centroid, totaling 88,851 probes per distance.

The table gives mean absolute channel change on a 0–255 scale, weighted by interpolated opacity. **Detail** compares the original base with and without the detail stage, keeping the layer present. **Pilot** swaps only the near level with detail active on both sides.

| Base LOD | Wall detail | Wall pilot | Mud detail | Mud pilot |
|---:|---:|---:|---:|---:|
| −3 | 8.577 | 1.952 | 1.927 | 0.506 |
| −2 | 4.273 | 1.919 | 1.024 | 0.490 |
| −1 | 2.071 | 1.921 | 0.479 | 0.488 |
| −0.5 | 3.338 | 0.990 | 0.722 | 0.252 |
| 0 | 5.369 | 0 | 1.170 | 0 |
| 1 | 4.120 | 0 | 0.911 | 0 |

At LOD 0, 1, 2, 4 and 6 all paired pilot samples matched exactly with detail fixed, both on and off. This follows from retaining every authored mip. The original detail map can still shift brightness at distance because its coarsest mean exceeds 127.5. Do not normalize it or bake it into a replacement.

### Vertex color sensitivity

At 004FEF85–A1 the draw path separates packed RGB and alpha and reads byte zero of an eight-byte vertex record through +472F4. The 004FE9D0 helper uses weight W from +472F8 and record byte L. It returns the original alpha and scales each RGB channel C before interpolation.

~~~
factor = 255 - floor(W * (255 - L) / 256)
output = floor(C * factor / 256)
~~~

The constructor writes W = 128 at 004DBCA3. Other paths can change it. Even at L = 255 a white input becomes 254. The mode 2 setup at 004DC62C–8C allocates the records, calls 004F8690 twice and passes two 120.0 values to 004DC150. That routine accumulates contributions, then stores a converted remainder from 255 or zero at 004DC297–BC. The actual record values are unknown.

As a separate sensitivity check, set W to 128 and all vertex records to one endpoint at a time. At LOD −3, the detail and pilot changes were 4.272 and 0.972 for the wall at L = 0, then 8.544 and 1.944 at L = 255. For mud they were 0.960 and 0.252, then 1.919 and 0.504. These uniform cases preserve the ordering. They cannot predict the spatial lighting pattern. The chart uses stored colors throughout for comparison with the earlier mip review.

### Next check for ENGINE

The two calls to 004F8690 first count and then populate per-vertex lists. At 004F8750–87DC the cell search uses a 50.0 offset on both horizontal axes. At 004F881E–88D6 each 64-byte cell leads to records spaced 60 bytes apart. The comparison uses the result of passing squared XYZ distance to the function at [0079E094] and a threshold from table +472D8 indexed by record word +6, scaled by record byte +4 divided by 255. The branch requires a strict less-than for finite values. Next, cross-check the record mapping and saved distance function before reconstructing any nonuniform color field.

### Reproduce locally

Use the existing private pilot outputs and STX dependencies. The optional [chart](../../staged/graphics/plot_ground_detail.py) creates `Docs/graphics/samples/ground-detail.png` once. The ignored image contains numerical diagnostics only. No game or GPU run is required.

~~~powershell
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$incident = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014'
foreach ($tool in 'ground_detail', 'detail_samples', 'plot_ground_detail') {
    $gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
    if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { break }
    if ($tool -eq 'plot_ground_detail' -and (Test-Path Docs/graphics/samples/ground-detail.png)) { continue }
    python -B "staged/graphics/$tool.py" $exe $incident
    if ($LASTEXITCODE -ne 0) { break }
}
~~~

## Not verified

No live stage binding, mip residency, driver behavior, camera footprint, visible quality or absence of shimmer is established. The chart excludes runtime vertex shading, fog, coverage and frame timing. No config, game file or texture was installed. The held pilots have no deployment route.

## Assumptions

For the numeric model, multiply the sampled base by normalized stored diffuse RGB. Apply the detail stage as `clamp(2 × current × detail / 255, 0, 255)` and use diffuse alpha separately. Assume straight blending and identical backgrounds. Use wrapped bilinear sampling with trilinear interpolation in code values. A 64² map repeated 36 times covers nine times as many texels per axis as the 256² base. Add log₂(9) to the unclamped original LOD, then clamp detail to levels 0–4. Using the extra 512² pilot to calculate this offset would shift the detail samples and confound the comparison.
