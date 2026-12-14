# Controller selection diagnostic on EVE

## Verified

Windows Release builds passed 24 default and 26 SDL checks. The offline reviewer read nine synthetic XInput trials and nine virtual SDL trials. A second review of fresh recordings passed all 18 with identical CSV hashes and report lines. No physical presses, game launch, Steam edits or real game files were needed.

| Check | Observed result |
| --- | --- |
| Select alone | Mission on release on both backends |
| Select first or Start first | One Pause each, 2.054 seconds of sampled overlap |
| Press both together | One Pause each, 2.587 seconds of sampled overlap |
| Staged controller layout | 16 binding properties, zero text matches, separate Start and Select assignments and all seven sources matched |

### Selection failures reproduced

The [direct host test](../../../Native/input/host_tests.cpp) first failed when one virtual pad held South and the other pressed and released South before the next sample. The direct host completed the pending pick. Only the driver had forwarded the extra button event to the picker.

A separate test failed when Guide was held across samples. It had no gameplay binding, so the picker saw an apparently idle controller. While testing the retry, SDL delivered a second raw Guide down without another gamepad down. The shared event handler now uses the open device's SDL mapping to identify such a press. A failed binding lookup on an open pad also cancels a pick. The raw input never produces an action.

With either pad as the candidate, the final host rejected the other pad's short South press before the held or release sample, a held Guide on the other pad and short Select, Start or Guide presses on the candidate. A clean retry selected the intended pad and stayed paused. The [trial picker test](../../../Native/input/picker_tests.cpp) swapped raw South and Guide in a process-local virtual fixture. The diagnostic followed the mapping. The recovery recorder retained its specific rejection for Guide already held during sampling.

### Local diagnostic captures

These files stay under the ignored `Native/input/build/` directory. The first two logs show failures before correction.

- `eve-sdl/controller_host-ea5fb9201ba5477cbcbe1935e2fe4a07.txt` and `eve-sdl/controller_host-baa25882ad404347b1744c9ecbd63175.txt`
- `eve-sdl/controller_host-07c0b9fec57b421e9a16c3c54beb8cb8.txt` and `eve-sdl/controller_selection-3f7dd27ce62747ca8f20d446aa62f04e.txt`
- `eve-default/discovery-regression-06aa0564ca394cd889c2bd237572954f.txt` and `eve-sdl/discovery-regression-2668730a517e49d799a6ab04885297db.txt`
- `eve-sdl/replay-d7b4e953844a4115a3625158a92a25e4.md` and `eve-sdl/discovery-replay-08fe624a07cf4b11a2eed0a01feb6e9c/diagnostic.md`

## Not verified

The two virtual pads model overlapping inputs. They do not establish that Steam exposes duplicate endpoints. XInput cannot observe an entire tap between polls. A raw Guide press requires a delivered joystick button event and an open pad. Axis or hat mappings and filtered events were outside this check. The two CTest wrappers that start child programs were omitted. The timing fixture and offline reviewer ran directly.

No live keyboard visibility, Steam routing, physical controller mode or in-game pause was observed. There is no visual capture.

## Assumptions

The embedding program drains the SDL queue before polling and keeps discovery handles open. A live check remains gated on Clint's approval for the lead to apply the staged per-game layout to an isolated shortcut. Follow the [EVE checklist](../EVE_CHECKLIST.md) in controller mode. Stop on any keyboard appearance.
