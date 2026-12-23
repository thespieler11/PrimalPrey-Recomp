# Fractional deadzone diagnostic

## Verified

The native profile format preserves fractions of a percentage point. Previously, the settings editor rounded the current value before moving one step. Calibration used that rounded value as its starting point. Three regression tests reproduced skipped steps, including an incorrect limit result when 95% could center the stick.

The editor and idle check now use the same 96 values from 0% through 95%. Manual adjustments select the next value in the requested direction. Calibration keeps an adequate deadzone and otherwise looks up the smallest step covering the observed radius.

- [Menu tests](../../../Native/input/menu_tests.cpp) passed 190 directional cases across 95 intervals on both sticks, including Undo and preservation of the active profile.
- [Calibration tests](../../../Native/input/calibration_tests.cpp) covered both sticks at 95 boundaries and immediately above them. A reading equal to 95% can use that step. A reading above it still exceeds the editor limit.
- [Handoff tests](../../../Native/input/handoff_tests.cpp) loaded 31.6% movement and 20.6% look with swapped sticks. Applying the preview saved 32% and 21% in generation 2 and preserved generation 1. Reload and explicit Resume passed from synthetic XInput to virtual SDL and in the reverse direction.

Windows x64 Release passed 24 default and 26 SDL CTest cases, plus two timing and seven virtual recording tests run with individual launch checks. Both offline reviews passed all 18 trials with 1,552 matching sample pairs. All 18 completed CSV hashes matched across builds. Each Select+Start order produced one Pause, and Select alone produced Mission on release. The staged Steam template retained separate assignments and seven controller sources.

### Local diagnostic captures

Paths are relative to the ignored `Native/input/build/` folder.

| Run | Path |
| --- | --- |
| Before | `eve-sdl/fractional-before-b1671ef6d3614149b884dfffee2bcd99.txt` |
| Default | `eve-default/fractional-after-7fcd63ffdebd4a1b91b9fd311903372d.txt` |
| SDL | `eve-sdl/fractional-after-7f07b3374c00402baccde7f9012da937.txt` |
| Saved fixture profiles | `eve-sdl/calibration handoff 443341447559100/fractional-*/pad-profile-*/controls.txt` |
| Timing | `eve-sdl/fractional-timing-d134a87d08924643b3a60eb7f9a871f7.txt` |
| Virtual recording | `eve-sdl/fractional-recording-3a65f30f337e406397966f2d27266ad6.txt` |
| Archive | `eve-sdl/replay-c018f1a7867b4760b99750f01a512fb9.md` |
| Rebuilt | `eve-sdl/timed recordings fao0091s/diagnostic.md` |

## Not verified

Physical controller drift, active Steam routing, keyboard visibility and gameplay integration remain unobserved. No real game or Steam settings changed.

## Assumptions

Preserve the precision of loaded settings until an explicit edit. Keep the existing one-percentage-point editor steps and the separate Apply action. Measurements used synthetic and virtual controllers only.
