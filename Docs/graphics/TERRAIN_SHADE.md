# Terrain shading from nearby placements

**Keep the cell search, the distance to the placement and the distance to the segment as separate steps.** Dropping the first two extended shading to 13,277 additional probes per hunt in the larger-radius experiment. This is a renderer fidelity check using synthetic placements. No trial or installation is involved.

## Verified

### How the renderer constructs the vertex byte

[terrain_shade.py](../../staged/graphics/terrain_shade.py) checks the pinned disk image, saved math dispatch and three local maps. Addresses below are preferred x86 virtual addresses. The final record byte feeds the [diffuse color calculation](GROUND_DETAIL.md) before texture sampling.

1. **Scale and key.** The type 13 loader at 0053283B and 00532859 reads two arrays of five bytes before the primary and alternate words. The five-way choice at 004F70B5 selects a pair. Equal endpoints use a fixed scale. Otherwise 004F7364–A0 adds a remainder to the low byte, excluding the upper endpoint for nonnegative random draws. In each 60-byte cell record the result occupies +4, primary ID +6, alternate ID +8 and XYZ +14/+18/+1C. Shading uses the primary ID even though the draw path can substitute an alternate.
2. **Radius.** The two passes through 004F8690 count then populate lists for eight-byte vertex records. For zero-origin maps, truncate (coordinate ± 50) / cell spacing, clip the interval to the grid and walk inclusive Z then X, preserving cell order. Compare 3D distance to the original placement against `table[primary] × scaleByte / 255` with strict less-than. The table is at parser +472D8. Retain repeated placements. The diagnostic rejects more than 255 entries per vertex.
3. **Endpoint.** The mode 2 call at 004DC68C passes 120.0 twice. Both horizontal additions at 004DC204 and 004DC21C use the same argument. At X + 120 and Z + 120, slot +1D4 resolves to 004E6C50. Its mode 2 branch uses the cell +20/+24 list, checks code 7 and calls 004DEBE0. The first accepted height initializes the result, including a negative height. Later higher hits replace it. A miss returns zero. The model reuses the [triangle height check](SHADOW_FALLBACK.md).
4. **Falloff.** For each accepted source, 004DBFE0 projects the vertex onto the finite segment between placement and endpoint. It clamps to the nearest end outside the segment. When the distance d to the segment is below radius r, 004DC26E adds `80 × (1 − d/r)` and stores the sum in single precision. 004DC297–BC stores zero for totals above 255 and otherwise converts 255 minus the total to a byte. The model uses truncation.
5. **Distance math.** The saved slot 0079E094 points to 005BAF00. The list test refines a reciprocal square root once. After the subtraction at 005BB470, slot 0079E0A4 points to 005BB1C0 which multiplies the squared length directly by its reciprocal square root estimate. Both handle zero separately. The optional [SSE helper](../../staged/graphics/terrain_rsqrt.cpp) reproduced those two instruction sequences on EVE. The control uses square root rounded to single precision.

The two hunts each allow scale bytes 5–39 for direct primary choices and 5–254 for models across the definitions. The gallery has only model choices with 25–249. These are unions across the five slots in each definition. They do not establish frequencies, actual placements or physical radii.

### Independent single-source tests on file geometry

At the reviewed constructor scale of 16, use each linked code-7 triangle once. Put one synthetic source at corner zero and test corners one and two. Discard sources outside the map. Each triangle is an independent experiment, including adjacent triangles sharing vertices. The radii 50 and 120 are deliberately chosen probes independent of the map scale bytes.

| Geometry | Anchors | Skipped | Height misses | Corner probes per radius |
|---|---:|---:|---:|---:|
| Each hunt | 28,257 | 360 | 74 | 56,514 |
| Gallery | 7,317 | 0 | 1,384 | 14,634 |

| Map | Radius | List accepts | Inside radius but outside cell search | Extra shaded probes with segment alone | Changed bytes with radial falloff | Changed bytes with sqrt | Changed color factors with sqrt |
|---|---:|---:|---:|---:|---:|---:|---:|
| Each hunt | 50 | 0 | 0 | 3,064 | 0 | 0 | 0 |
| Each hunt | 120 | 140 | 30 | 13,277 | 61 | 2 | 1 |
| Gallery | 50 | 11,858 | 0 | 598 | 5,574 | 30 | 16 |
| Gallery | 120 | 13,602 | 329 | 453 | 6,112 | 12 | 3 |

The radial comparison retains both list tests and changes only the falloff distance. Using ordinary square root changed zero list decisions here. The byte differences came from segment distances. At radius 120, zero-based hunt face 12398 corner 1 produced 113.975143 versus 114.000183, giving bytes 250 versus 251. Face 15274 corner 1 gave 112.498154 versus 112.503159 and bytes 249 versus 250. Only the second pair changes the integer color factor at weight 128. Final pixel differences depend on the original RGB and subsequent stages.

The [local chart generator](../../staged/graphics/plot_terrain_shade.py) uses a separate 400 × 400 flat grid, source (200,0,200), endpoint (320,0,320), cell side 64 and radius 120. Ordinary square root gives 45,213 affected points for a plain radial field, 85,893 for the unrestricted segment and 25,955 for the complete model. The ignored chart is `Docs/graphics/samples/terrain-shade.png`. It contains no game art.

### Reproduction

Use the graphics worktree root. The pure Python path needs no build. For the optional EVE comparison, use a local x64 MSVC developer shell with the Windows SDK and an unused output directory. The helper is offline only and must stay in the ignored lane output folder. The plot uses the existing local Pillow package and Windows Segoe UI.

~~~powershell
function Confirm-GraphicsIdle {
    $gate = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane graphics
    if ($LASTEXITCODE -ne 0 -or $gate -ne 'NOT_GAMING') { throw "Stop graphics work $gate" }
}
$env:PYTHONPATH = 'Tools/stx/out/deps;Tools/stx;staged/graphics'
$exe = 'H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe'
$dump = 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014\PrimalPrey.exe.160164.dmp'
Confirm-GraphicsIdle
python -B staged/graphics/terrain_shade.py $exe $dump
if ($LASTEXITCODE) { throw 'Control failed' }

# Optional local helper, built once in a fresh lane output directory.
if (-not (Test-Path staged/graphics/out/terrain01)) {
    Confirm-GraphicsIdle
    $dir = New-Item -ItemType Directory -Path staged/graphics/out/terrain01 -ErrorAction Stop
    Push-Location -LiteralPath $dir.FullName
    try {
        cl.exe /nologo /LD /O2 /MT /W4 /fp:strict ..\..\terrain_rsqrt.cpp /link /incremental:no
        if ($LASTEXITCODE) { throw 'Build failed' }
    } finally { Pop-Location }
}
Confirm-GraphicsIdle
python -B staged/graphics/terrain_shade.py $exe $dump --native
if ($LASTEXITCODE) { throw 'SSE comparison failed' }
if (-not (Test-Path Docs/graphics/samples/terrain-shade.png)) {
    Confirm-GraphicsIdle
    python -B staged/graphics/plot_terrain_shade.py
}
~~~

## Not verified

No gameplay, rendered lighting, live placement records or actual scene radii were observed. Matching a saved dispatch table does not prove the same instructions execute on every machine. No deployment, visual improvement, performance claim or graphics fix follows from this experiment.

## Assumptions

The CPU model uses zero-origin maps, the constructor scale, the existing file triangle lists as the mode 2 height candidate set, Python double precision for intermediate x87 operations and explicit single-precision stores. The synthetic sources deliberately isolate geometry and arithmetic. An endpoint miss is counted even when the list rejects that source.

Next, reconstruct the +472D8 table before tying the study to specific assets. At 004F660F the direct path reads a signed word at texture +2A. The model path sets flags per referenced vertex at 004F62EF and 004F633D. Bit 2 gates a maximum Y calculation at 004F63EB–6411. The result is rescaled at 004F6470–64CB. Check the selected model frame, grouping flags and scale divisor against the local tree models before using those values.
