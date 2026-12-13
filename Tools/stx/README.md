# STEX v1 PNG converter

## Verified

On the local 1.0.0.1 manifest, 307/307 STX files (14,887,468 bytes) passed SHA-256 input checks and exact byte comparison after 765 separate PNG encodes and decodes. All 72 files with regions are included.

| STX | Exact files | PNG representation |
|---|---:|---|
| 888 | 217/217 | BGR to RGB |
| 8888 | 87/87 | BGR and separate byte mask to RGBA |
| 555 | 1/1 | Three 5-bit channels expanded to RGB, spare bit preserved |
| 5551 | 2/2 | Same packing plus raw separate alpha bytes, including values 0 and 1 |

A bundle contains one editable PNG per level, `header.bin` through the mip table and, for 555/5551 only, a bit-packed plane for bit 15 per level. No original color payload is copied into the header. The writer regenerates every pixel from PNGs, including hidden RGB under alpha zero. Opaque metadata and offsets remain byte-exact. The audit uses the same converter in memory. A changed-pixel test checks that edits reach STX.

### Run from the lane root with Python 3.11

```powershell
# Once in a clean checkout
python -m pip install --target Tools/stx/out/deps -r Tools/stx/requirements.txt
$env:PYTHONPATH = 'Tools/stx/out/deps'
python -B Tools/stx/test_stx.py -v
$game = 'H:\Primal Prey Recomp\Primal Prey'
python -B Tools/stx/stx.py audit "$game\Home" 'H:\Primal Prey Recomp\Lab\manifest.json'
python -B Tools/stx/stx.py preview "$game\Home\models\trees\models\cycad.stx" Tools/stx/out/cycad.png
python -B Tools/stx/stx.py unpack "$game\Home\2d art\Ground textures\wall_sides.stx" Tools/stx/out/wall
python -B Tools/stx/stx.py pack Tools/stx/out/wall Tools/stx/out/wall-roundtrip.stx
```

Use a fresh scratch destination for each operation. Existing destinations are refused. Keep all bundles private. 210 files declare `Externalized=Yes`. Their embedded PNGs represent stored bytes only. Use `preview` for the larger linked image as in the [pilot](../../Docs/graphics/samples/README.md). It resolves explicit sibling JPEGs, or uses embedded mip zero for a regular texture. The audit verified 210 color and 52 alpha references against the manifest, with all paired dimensions matching. Never infer externalization solely from dimensions or a filename tag. A preview is for viewing only. Keep the whole bundle for repacking.

## Not verified

Byte identity does not establish runtime color space, 5551 visibility, alpha cutoff, selected external sources, region coordinate units or resizing support. The converter deliberately rejects changed dimensions and RGB/RGBA mode. A missing mip or sidecar is an error. Editing a packed format requantizes RGB to 5 bits. Keep masks raw and edit authored mips consistently.

## Assumptions

For private offline review only. The lead would need separate approval for any test deployment. Do not copy these files into the game or Lab. To withdraw an experiment, stop using its scratch output. Keep the pinned original untouched.
