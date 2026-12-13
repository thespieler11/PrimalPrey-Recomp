# Private texture study · pilot01

## Verified

**Keep the originals.** Waifu2x photo 2× is the better candidate for a second wall and mud trial. The current pass falls short of a general remaster. It preserves more mud grain than the Real-ESRGAN comparison, adds distracting fine patterns on the forest floor and does little for mask-driven UI.

Open `H:\PP-lanes\graphics\Docs\graphics\samples\pilot01.png` on EVE for the bright before/after sheet. Its SHA-256 is `E384537B6504FCB5A01ECEB22FBB9203D5F801A447B6DDAA94D34D152A986C14`. The image and scratch art are private, ignored by Git and reproducible from the supplied installation. There is no exposure boost or color grade. Nearest neighbor on the left makes the stored pixels visible at the same size as the 2× result. This is an offline crop comparison, independent of the game's runtime filter.

### GPU and tool selection

Both official Windows Vulkan builds completed locally with GPU 0 selected, identified by each as the NVIDIA GeForce RTX 5090. Driver query returned 621.47. The prescribed lock returned `NOT_GAMING` before each GPU invocation. No external inference or asset uploads.

| Candidate | Evidence and license | Decision |
|---|---|---|
| [waifu2x-ncnn-vulkan 20250915](https://github.com/nihui/waifu2x-ncnn-vulkan/releases/tag/20250915) | [Vulkan implementation](https://github.com/nihui/waifu2x-ncnn-vulkan/blob/20250915/LICENSE) and [upstream waifu2x](https://github.com/nagadomi/waifu2x/blob/master/LICENSE) use MIT. Eight completed with `models-upconv_7_photo -s 2 -n -1 -g 0 -j 1:1:1 -t 384`. | Selected for direct 2× photo scaling with denoising disabled. Binary, runtime and model hash pins in [pilot.py](../../../Tools/stx/pilot.py). |
| [Real-ESRGAN portable v0.2.5.0](https://github.com/xinntao/Real-ESRGAN/releases/tag/v0.2.5.0) | [Core](https://github.com/xinntao/Real-ESRGAN/blob/master/LICENSE) BSD-3-Clause, [NCNN Vulkan code](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan/blob/master/LICENSE) MIT. One matched mud input, `realesrgan-x4plus -s 4 -g 0 -j 1:1:1 -t 384`. 288² to 1152², removed 64 px padding on each side then Lanczos to 512². | Sharper fissures but conspicuously smooth interiors with new fine lines. Reject this pass. No claim about untested models, including native x2plus. |

Archive SHA-256 for waifu2x matched the GitHub release digest `7425be94b94e4c8f37a1e433ac0e0100c43790e2c37418f4b65d8235adfbdc87`. Local Real-ESRGAN archive digest `abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d` is an observation only. Keep licenses, notices and disclaimers with any future authorized redistribution. Review exact weights, bundled libraries, runtimes, fonts and game rights separately. No third-party binaries, weights or game art in the commit.

### What changed

The [sheet generator](../../../Tools/stx/sheet.py) checks output sizes and exact nearest-expanded alpha, then measures mean absolute RGB error after 2×2 box reduction to source size, weighted by original alpha. Smaller means closer to source at low resolution, which alone cannot establish added detail. The control uses Pillow Lanczos 2×. Values are channel levels out of 255. The same mud test gave **4.026** for Real-ESRGAN after normalization to 2×.

| Source | Waifu2x | Control | Visual read |
|---|---:|---:|---|
| wall_sides | 0.244 | 0.722 | Panel edges hold. Surface chips have stronger outlines. Review at normal scale. |
| cracked_mud2 | 0.372 | 0.891 | Main cracks and grain survive. Some smaller edges look etched. Best candidate. |
| forest2 | 0.646 | 1.345 | Busy, wiry marks replace subtle grass texture. Hold. |
| cycad | 0.282 | 0.451 | Leaf shapes hold but the central mass stays soft and blocky. |
| araucaria | 0.398 | 0.794 | Branch tips remain fuzzy. Changing color alone cannot recover the mask. |
| hud_compass | 0.424 | 0.181 | No convincing improvement to the lettering. Keep original. |
| hud_icon_health | 0.000 | 0.000 | Flat red under a mask. No benefit. |
| trex_m_head | 0.992 | 1.573 | Eye and plate pattern remain recognizable. Highlights look harder and speckled. Hold pending a mapped comparison. |

Six embedded STX images and two explicitly externalized 256² JPEG color/alpha pairs (cycad and araucaria). Seven outputs are 512² and the health icon is 128². Color only entered the model. Pad 16 px by wrapping the wall and ground, reflecting elsewhere. Crop the doubled padding and restore alpha separately. The foliage preview uses the grayscale sibling as straight alpha. All inputs matched the installation manifest.

Checked 3×3 repeats at the tile junction for wall, mud and forest. The wall has a dark horizontal joint already in the source. The crops show no obvious new hard break on mud or forest. Local scratch under `Tools/stx/out/pilot01/` contains `source/`, `after/`, `tile-check.png` (nearest, waifu2x, Lanczos) and `mud-comparison.png` (nearest, Lanczos, waifu2x, Real-ESRGAN).

For wall and mud, also box-reduced the source and candidate independently to each stored mip size. Across 128² through 4², mean absolute RGB differences against the authored levels ranged from 1.594 to 2.042 for the wall candidate and 0.583 to 3.692 for mud. Even reducing the original base gave nonzero differences. Retain authored lower levels in any future native override and verify the transition to them.

### Reproduce the eight-sample sheet

Use the [PNG tool dependencies](../../../Tools/stx/README.md), a fresh alphanumeric ID and the verified Windows release extracted under `Tools/stx/out/vendor/waifu2x-ncnn-vulkan-20250915-windows/`. Run from the graphics root on EVE. The GPU command checks the prescribed lock immediately before inference and aborts unless it gets an exact clear result. Keep device 0 only on this verified adapter ordering.

```powershell
$env:PYTHONPATH = 'Tools/stx/out/deps'
python -B Tools/stx/pilot.py prepare pilot02
python -B Tools/stx/pilot.py gpu pilot02
python -B Tools/stx/sheet.py pilot02
```

## Not verified

Rendered fidelity in motion, mip stability, correct runtime mask interpretation, UV seams on the actor, installed game behavior and distribution rights remain open. No upscaled texture has been repacked or applied.

## Assumptions

Treat these results as a comparison only. Keep color and coverage independent. Next compare surface candidates over the authored mip chain and use an approved mapped view before promotion. Require reference-matched higher-resolution source detail for a convincing actor or foliage upgrade. Leave the HUD unchanged.
